#pragma once
#include <Adapter/SocketAdapter.h>
#include <Utilities/Time/Ticks.h>
#include <cerrno>
#include <cstdio>
#include <cstring>


using ASocket = class SocketAdapterESP;


// True once esp_netif_init() has started the TCP/IP stack. Any lwIP call made before that fails an assert and resets the
// chip, so every socket port checks this first. esp_netif_deinit() is documented to return ESP_ERR_NOT_SUPPORTED once the
// stack is initialised and ESP_ERR_INVALID_STATE before that. Deinitialisation is not implemented, so the call changes
// nothing. If it is ever implemented, this probe has to be replaced. Checked against ESP-IDF 5.5.
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(6, 0, 0)
	#warning "VHAL: LwipStackStarted() probes esp_netif_deinit(); check that it still has no side effects"
#endif
inline bool LwipStackStarted() {
	return esp_netif_deinit() == ESP_ERR_NOT_SUPPORTED;
}


// sin_addr is in network byte order, so its bytes in memory are the octets as written, as in Resolve().
inline Endpoint LwipEndpointOf(const sockaddr_in& address) {
	Endpoint endpoint;
	std::memcpy(endpoint.address.bytes, &address.sin_addr, Ipv4Address::size);
	endpoint.port = ntohs(address.sin_port);
	return endpoint;
}


inline sockaddr_in LwipAddressOf(const Endpoint& endpoint) {
	sockaddr_in address = {};
	address.sin_family = AF_INET;
	address.sin_port = htons(endpoint.port);
	std::memcpy(&address.sin_addr, endpoint.address.bytes, Ipv4Address::size);
	return address;
}


template <uint8 MaxConnections>
class SocketListenerAdapterESP;


// TCP, UDP and TLS client sockets on the ESP-IDF lwIP stack and esp-tls. The link underneath is whatever network
// interface is up; the adapter does not bring it up.
//
// The lwip_* names are used on purpose: the POSIX names may be redefined as macros by the lwIP configuration.
// Connections are blocking. SO_RCVTIMEO is the I/O timeout, so a Read() waits at most that long. A zero I/O timeout
// cannot use SO_RCVTIMEO (lwIP treats 0 as "wait forever"), so Read() switches the socket to O_NONBLOCK for that one
// call. SO_SNDTIMEO is the I/O timeout as well, or the connect timeout when the I/O timeout is 0.
class SocketAdapterESP : public SocketAdapter {
protected:
	int socketHandle = -1;
	esp_tls_t *tls = nullptr;
	// Set for a connection that a SocketListenerAdapterESP accepted. It is already open, so Open() refuses it.
	bool accepted = false;


public:
	template <uint8 MaxConnections>
	friend class SocketListenerAdapterESP;


	SocketAdapterESP() = default;

	SocketAdapterESP(const SocketAdapterESP&) = delete;
	SocketAdapterESP& operator=(const SocketAdapterESP&) = delete;

	// A connection that was never set up through SetParameters() can still be open, so it is closed here too.
	~SocketAdapterESP() {
		if (peripheryState == PeripheryState::initialized) {
			Deinitialization();
		} else {
			Close();
		}
	}


	ResultStatus Open(const char *host, uint16 port) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		// Checked before Close(), which would otherwise close the accepted connection this adapter holds.
		if (accepted) {
			return ResultStatus::invalidParameter;
		}

		if (!LwipStackStarted()) {
			return ResultStatus::noInit;
		}

		if (host == nullptr || host[0] == '\0' || parameters.connectTimeoutMs == 0) {
			return ResultStatus::invalidParameter;
		}

		Close();

		if (parameters.protocol == Protocol::Tls) {
			return OpenTls(host, port);
		}

		return OpenSocket(host, port);
	}


	void SetIoTimeout(uint32 val) override {
		SocketAdapter::SetIoTimeout(val);
		int fd = Descriptor();
		if (fd >= 0) {
			// A failure here is not reported: the next Read() or Write() then uses the previous limit.
			SetTimeouts(fd);
		}
	}


	ResultStatus Close() override {
		if (tls != nullptr) {
			esp_tls_conn_destroy(tls);
			tls = nullptr;
		}

		if (socketHandle >= 0) {
			lwip_close(socketHandle);
			socketHandle = -1;
		}

		return ResultStatus::ok;
	}


	// Closes the connection, then marks the adapter deinitialized. Call it from the task that uses the socket: a Read() or a
	// Write() on another task has no lock and may still be inside lwIP. The lwIP stack, the netif, the DNS and the Wi-Fi link
	// are not this adapter's, so they stay up.
	ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		Close();
		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}


	bool IsOpen() const override {
		return socketHandle >= 0 || tls != nullptr;
	}


	Result<Ipv4Address> Resolve(const char *host) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (!LwipStackStarted()) {
			return ResultStatus::noInit;
		}

		if (host == nullptr || host[0] == '\0') {
			return ResultStatus::invalidParameter;
		}

		addrinfo hints = {};
		hints.ai_family = AF_INET;
		hints.ai_socktype = SOCK_STREAM;

		addrinfo *info = nullptr;
		if (lwip_getaddrinfo(host, nullptr, &hints, &info) != 0 || info == nullptr) {
			return ResultStatus::notFound;
		}

		// sin_addr is in network byte order, so its bytes in memory are the octets as written.
		Ipv4Address result;
		const sockaddr_in *address = reinterpret_cast<const sockaddr_in *>(info->ai_addr);
		std::memcpy(result.bytes, &address->sin_addr, Ipv4Address::size);
		lwip_freeaddrinfo(info);

		return result;
	}


	// lwip_getpeername() reads the socket under a TLS connection too, through Descriptor().
	Result<Endpoint> GetPeer() override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		int socketDescriptor = Descriptor();
		if (socketDescriptor < 0) {
			return ResultStatus::noConnection;
		}

		sockaddr_in peer = {};
		socklen_t length = sizeof(peer);
		if (lwip_getpeername(socketDescriptor, reinterpret_cast<sockaddr *>(&peer), &length) != 0) {
			return ResultStatus::noConnection;
		}

		return LwipEndpointOf(peer);
	}


	ResultStatus WriteByteArray(const uint8 *buffer, uint32 size) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (!IsOpen()) {
			return ResultStatus::noInit;
		}

		uint32 sent = 0;
		while (sent < size) {
			if (tls != nullptr) {
				ssize_t result = esp_tls_conn_write(tls, buffer + sent, size - sent);
				// After a send timeout the TLS state is unknown, so a retry would mix records: report it instead.
				if (result == ESP_TLS_ERR_SSL_WANT_WRITE || result == ESP_TLS_ERR_SSL_WANT_READ) {
					return ResultStatus::timeout;
				}
				if (result <= 0) {
					return ResultStatus::writeError;
				}
				sent += static_cast<uint32>(result);
			} else {
				ssize_t result = lwip_send(socketHandle, buffer + sent, size - sent, 0);
				if (result < 0) {
					if (errno == EAGAIN || errno == EWOULDBLOCK) {
						return ResultStatus::timeout;
					}
					return ResultStatus::writeError;
				}
				if (result == 0) {
					return ResultStatus::writeError;
				}
				sent += static_cast<uint32>(result);
			}
		}

		return ResultStatus::ok;
	}


	Result<uint32> ReadByteArray(uint8 *buffer, uint32 size) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (!IsOpen()) {
			return ResultStatus::noInit;
		}

		if (size == 0) {
			return ResultStatus::invalidParameter;
		}

		// mbedTLS keeps a partly received record when a read returns WANT_READ, so the next Read() continues it.
		if (tls != nullptr) {
			ssize_t result = 0;
			if (ioTimeout == 0) {
				result = ReadTlsNonBlocking(buffer, size);
			} else {
				result = esp_tls_conn_read(tls, buffer, size);
			}

			if (result > 0) {
				return static_cast<uint32>(result);
			}
			if (result == 0) {
				return ResultStatus::connectionClosed;
			}
			if (result == ESP_TLS_ERR_SSL_WANT_READ || result == ESP_TLS_ERR_SSL_WANT_WRITE) {
				return ResultStatus::timeout;
			}
			return ResultStatus::readError;
		}

		int flags = (ioTimeout == 0) ? MSG_DONTWAIT : 0;
		ssize_t result = lwip_recv(socketHandle, buffer, size, flags);
		if (result > 0) {
			return static_cast<uint32>(result);
		}
		if (result == 0) {
			return ResultStatus::connectionClosed;
		}
		if (errno == EAGAIN || errno == EWOULDBLOCK) {
			return ResultStatus::timeout;
		}
		return ResultStatus::readError;
	}


protected:
	ResultStatus Initialization() override {
		ResultStatus status = BeforeInitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		Close();
		return AfterInitialization();
	}


private:
	static timeval MakeTimeval(uint32 milliseconds) {
		timeval value = {};
		Ticks::Split split = Ticks::SplitMs(milliseconds);
		value.tv_sec = static_cast<time_t>(split.seconds);
		value.tv_usec = static_cast<suseconds_t>(split.microseconds);
		return value;
	}


	// Takes over the descriptor of a connection that a listener accepted. The connection is open and initialized; the
	// socket is switched to blocking, because the listener's non-blocking flag can pass to the accepted socket.
	void Adopt(int descriptor) {
		Close();
		socketHandle = descriptor;
		accepted = true;
		peripheryState = PeripheryState::initialized;

		int flags = lwip_fcntl(descriptor, F_GETFL, 0);
		if (flags >= 0) {
			lwip_fcntl(descriptor, F_SETFL, flags & ~O_NONBLOCK);
		}

		parameters = Parameters{};
		SetIoTimeout(DefaultIoTimeoutMs);
	}


	// Applies the I/O timeout to reads. Writes use the I/O timeout, or the connect timeout when that is 0, because a
	// zero SO_SNDTIMEO would also wait forever.
	bool SetTimeouts(int fd) const {
		timeval readLimit = MakeTimeval(ioTimeout);
		if (lwip_setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &readLimit, sizeof(readLimit)) != 0) {
			return false;
		}

		uint32 writeMs = (ioTimeout > 0) ? ioTimeout : parameters.connectTimeoutMs;
		timeval writeLimit = MakeTimeval(writeMs);
		return lwip_setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &writeLimit, sizeof(writeLimit)) == 0;
	}


	// The socket under the connection: the TCP socket for Tcp and Udp, the TLS transport's socket for Tls. -1 when
	// nothing is open.
	int Descriptor() const {
		if (tls != nullptr) {
			int fd = -1;
			if (esp_tls_get_conn_sockfd(tls, &fd) != ESP_OK) {
				return -1;
			}

			return fd;
		}

		return socketHandle;
	}


	// One TLS read with O_NONBLOCK set on the socket, so it returns EWOULDBLOCK (mapped to WANT_READ) instead of
	// waiting. The previous flags are restored afterwards.
	ssize_t ReadTlsNonBlocking(uint8 *buffer, uint32 size) {
		int fd = Descriptor();
		if (fd < 0) {
			return ESP_TLS_ERR_SSL_WANT_READ;
		}

		int flags = lwip_fcntl(fd, F_GETFL, 0);
		if (flags < 0 || lwip_fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
			return ESP_TLS_ERR_SSL_WANT_READ;
		}

		ssize_t result = esp_tls_conn_read(tls, buffer, size);
		lwip_fcntl(fd, F_SETFL, flags);
		return result;
	}


	ResultStatus OpenSocket(const char *host, uint16 port) {
		addrinfo hints = {};
		hints.ai_family = AF_INET;
		hints.ai_socktype = (parameters.protocol == Protocol::Udp) ? SOCK_DGRAM : SOCK_STREAM;

		char service[6] = {};
		snprintf(service, sizeof(service), "%u", static_cast<unsigned int>(port));

		addrinfo *info = nullptr;
		if (lwip_getaddrinfo(host, service, &hints, &info) != 0 || info == nullptr) {
			return ResultStatus::notFound;
		}

		int fd = lwip_socket(info->ai_family, info->ai_socktype, info->ai_protocol);
		if (fd < 0) {
			lwip_freeaddrinfo(info);
			return ResultStatus::noConnection;
		}

		ResultStatus status = ConnectWithTimeout(fd, info->ai_addr, info->ai_addrlen);
		lwip_freeaddrinfo(info);

		if (status == ResultStatus::ok && !SetTimeouts(fd)) {
			status = ResultStatus::noConnection;
		}

		if (status != ResultStatus::ok) {
			lwip_close(fd);
			return status;
		}

		socketHandle = fd;
		return ResultStatus::ok;
	}


	// The socket is non-blocking only while connecting, so the timeout can be applied to the connect itself.
	ResultStatus ConnectWithTimeout(int fd, const sockaddr *address, socklen_t length) {
		int flags = lwip_fcntl(fd, F_GETFL, 0);
		if (flags < 0 || lwip_fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
			return ResultStatus::noConnection;
		}

		ResultStatus status = ResultStatus::ok;
		if (lwip_connect(fd, address, length) != 0) {
			status = (errno == EINPROGRESS) ? WaitForConnect(fd) : ResultStatus::noConnection;
		}

		if (lwip_fcntl(fd, F_SETFL, flags) < 0 && status == ResultStatus::ok) {
			status = ResultStatus::noConnection;
		}

		return status;
	}


	ResultStatus WaitForConnect(int fd) {
		fd_set writeSet;
		FD_ZERO(&writeSet);
		FD_SET(fd, &writeSet);

		timeval limit = MakeTimeval(parameters.connectTimeoutMs);
		int ready = lwip_select(fd + 1, nullptr, &writeSet, nullptr, &limit);
		if (ready == 0) {
			return ResultStatus::timeout;
		}
		if (ready < 0) {
			return ResultStatus::noConnection;
		}

		// A refused connection also makes the socket writable, so SO_ERROR is what tells the two apart.
		int error = 0;
		socklen_t length = sizeof(error);
		if (lwip_getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &length) != 0 || error != 0) {
			return ResultStatus::noConnection;
		}

		return ResultStatus::ok;
	}


	ResultStatus OpenTls(const char *host, uint16 port) {
		esp_tls_cfg_t cfg = {};
		// esp-tls bounds only the TCP connect and the handshake with this value; reads use the I/O timeout afterwards.
		cfg.timeout_ms = static_cast<int>(parameters.connectTimeoutMs);

		if (parameters.caCertificate != nullptr) {
			cfg.cacert_buf = reinterpret_cast<const unsigned char *>(parameters.caCertificate);
			// mbedTLS counts the terminating zero of PEM text.
			cfg.cacert_bytes = static_cast<unsigned int>(std::strlen(parameters.caCertificate) + 1);
		} else {
#if CONFIG_MBEDTLS_CERTIFICATE_BUNDLE
			cfg.crt_bundle_attach = esp_crt_bundle_attach;
#else
			return ResultStatus::notSupported;
#endif
		}

		tls = esp_tls_init();
		if (tls == nullptr) {
			return ResultStatus::outOfMemory;
		}

		if (esp_tls_conn_new_sync(host, static_cast<int>(std::strlen(host)), port, &cfg, tls) != 1) {
			esp_tls_conn_destroy(tls);
			tls = nullptr;
			return ResultStatus::noConnection;
		}

		int fd = -1;
		if (esp_tls_get_conn_sockfd(tls, &fd) != ESP_OK || !SetTimeouts(fd)) {
			Close();
			return ResultStatus::noConnection;
		}

		return ResultStatus::ok;
	}
};
