#pragma once
#include <Adapter/SocketAdapter.h>
#include <Adapter/Port/Host/SocketHostPlatform.h>
#include <Utilities/Result/Result.h>
#include <functional>

// HOST ONLY. This header is never built for a target: it is the PC's socket, Winsock2 on Windows and POSIX elsewhere,
// so the host tests run the client and server code on the PC. Tcp is the only protocol. Tls and Udp return notSupported,
// so a test never runs over plain TCP by mistake. The UDP case is SocketAdapter's connected form; the unconnected one is
// DatagramAdapterHost.h.
template <uint8 MaxConnections>
class SocketListenerAdapterHost;


class SocketAdapterHost : public SocketAdapter {
public:
	// Runs before every read, so a test can defragment a heap between reads.
	std::function<void()> beforeRead;


private:
	SocketHostPlatform::Handle descriptor = SocketHostPlatform::InvalidHandle;
	// Set for a connection that a listener accepted. Such a connection is already open, so Open() refuses it.
	bool accepted = false;


public:
	template <uint8 MaxConnections>
	friend class SocketListenerAdapterHost;


	SocketAdapterHost() = default;

	SocketAdapterHost(const SocketAdapterHost&) = delete;
	SocketAdapterHost& operator=(const SocketAdapterHost&) = delete;

	// A connection that was never set up through SetParameters() can still be open, so it is closed here too.
	~SocketAdapterHost() {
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

		Close();
		if (parameters.protocol != SocketAdapter::Protocol::Tcp) {
			return ResultStatus::notSupported;
		}

		if (host == nullptr || host[0] == '\0' || parameters.connectTimeoutMs == 0) {
			return ResultStatus::invalidParameter;
		}

		Result<Ipv4Address> address = Resolve(host);
		if (address.IsErr()) {
			return address.Error();
		}

		SocketHostPlatform::Handle handle = SocketHostPlatform::CreateStream();
		if (!SocketHostPlatform::IsValid(handle)) {
			return ResultStatus::noConnection;
		}

		sockaddr_in peer = SocketHostPlatform::ToSockaddr(Endpoint{ address.Value(), port });
		ResultStatus status = ConnectWithTimeout(handle, peer, parameters.connectTimeoutMs);
		if (status == ResultStatus::ok) {
			// Small requests are sent at once instead of waiting for the next segment to fill.
			int one = 1;
			SocketHostPlatform::SetOption(handle, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
		} else {
			SocketHostPlatform::CloseSocket(handle);
			return status;
		}

		descriptor = handle;
		ApplySendTimeout();
		return ResultStatus::ok;
	}


	// The I/O limit is applied by select() on each Read(), so it is read at the next call. Only Write() needs a socket
	// option, because a blocking send cannot be waited on with select() for a partly sent buffer.
	void SetIoTimeout(uint32 val) override {
		SocketAdapter::SetIoTimeout(val);
		ApplySendTimeout();
	}


	ResultStatus Close() override {
		if (SocketHostPlatform::IsValid(descriptor)) {
			SocketHostPlatform::CloseSocket(descriptor);
			descriptor = SocketHostPlatform::InvalidHandle;
		}

		return ResultStatus::ok;
	}


	// Closes the connection, then marks the adapter deinitialized, as SocketAdapterESP does.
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
		return SocketHostPlatform::IsValid(descriptor);
	}


	Result<Ipv4Address> Resolve(const char *host) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (host == nullptr || host[0] == '\0') {
			return ResultStatus::invalidParameter;
		}

		if (!SocketHostPlatform::Start()) {
			return ResultStatus::noConnection;
		}

		addrinfo hints{};
		hints.ai_family = AF_INET;
		hints.ai_socktype = SOCK_STREAM;
		addrinfo *found = nullptr;
		if (getaddrinfo(host, nullptr, &hints, &found) != 0 || found == nullptr) {
			return ResultStatus::notFound;
		}

		Endpoint endpoint = SocketHostPlatform::ToEndpoint(*reinterpret_cast<const sockaddr_in *>(found->ai_addr));
		freeaddrinfo(found);
		return endpoint.address;
	}


	Result<Endpoint> GetPeer() override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (!IsOpen()) {
			return ResultStatus::noConnection;
		}

		sockaddr_in peer{};
		if (!SocketHostPlatform::GetPeerName(descriptor, peer)) {
			return ResultStatus::noConnection;
		}

		return SocketHostPlatform::ToEndpoint(peer);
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
			int count = SocketHostPlatform::Send(descriptor, buffer + sent, size - sent);
			if (count > 0) {
				sent += static_cast<uint32>(count);
			} else if (count < 0 && SocketHostPlatform::IsInterrupted(SocketHostPlatform::LastError())) {
				continue;
			} else if (count < 0 && SocketHostPlatform::IsSendTimedOut(SocketHostPlatform::LastError())) {
				return ResultStatus::timeout;
			} else {
				return ResultStatus::writeError;
			}
		}

		return ResultStatus::ok;
	}


	Result<uint32> ReadByteArray(uint8 *buffer, uint32 size) override {
		if (beforeRead) {
			beforeRead();
		}

		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (!IsOpen()) {
			return ResultStatus::noInit;
		}

		if (size == 0) {
			return ResultStatus::invalidParameter;
		}

		// select() carries the limit. SO_RCVTIMEO cannot express 0, which lwIP and POSIX both read as "wait forever", and
		// a select() with a zero limit only polls, which is what a zero I/O timeout asks for.
		int ready = SocketHostPlatform::WaitReady(descriptor, ioTimeout, false);
		if (ready == 0) {
			return ResultStatus::timeout;
		}

		if (ready < 0) {
			return ResultStatus::readError;
		}

		while (true) {
			int count = SocketHostPlatform::Receive(descriptor, buffer, size);
			if (count > 0) {
				return static_cast<uint32>(count);
			}

			if (count == 0) {
				return ResultStatus::connectionClosed;
			}

			if (SocketHostPlatform::IsInterrupted(SocketHostPlatform::LastError())) {
				continue;
			}

			if (SocketHostPlatform::IsWouldBlock(SocketHostPlatform::LastError())) {
				return ResultStatus::timeout;
			}

			return ResultStatus::readError;
		}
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
	// Takes over a connection that a listener accepted. The connection is open and initialized; Open() refuses it.
	void Adopt(SocketHostPlatform::Handle handle) {
		Close();
		descriptor = handle;
		accepted = true;
		peripheryState = PeripheryState::initialized;
		// The listener is non-blocking, and the accepted socket may inherit that mode, which would turn every Read() into a
		// poll. The connection must block, as a client connection does.
		SocketHostPlatform::SetBlocking(handle, true);
		parameters = Parameters{};
		SetIoTimeout(DefaultIoTimeoutMs);
	}


	// Writes wait for the I/O timeout, or for the connect timeout when the I/O timeout is 0.
	void ApplySendTimeout() {
		if (!IsOpen()) {
			return;
		}

		uint32 writeMs = (ioTimeout > 0) ? ioTimeout : parameters.connectTimeoutMs;
		SocketHostPlatform::SetSendTimeout(descriptor, writeMs);
	}


	// A non-blocking connect, so the timeout is the select() limit and not the OS connect timeout, which Winsock does not
	// apply to SO_SNDTIMEO. A refused or failed connect is noConnection; no answer within the limit is timeout.
	static ResultStatus ConnectWithTimeout(SocketHostPlatform::Handle handle, const sockaddr_in& peer, uint32 timeoutMs) {
		if (!SocketHostPlatform::SetBlocking(handle, false)) {
			return ResultStatus::noConnection;
		}

		int error = SocketHostPlatform::StartConnect(handle, peer);
		if (error != 0) {
			if (!SocketHostPlatform::IsConnectPending(error)) {
				return ResultStatus::noConnection;
			}

			int ready = SocketHostPlatform::WaitReady(handle, timeoutMs, true);
			if (ready == 0) {
				return ResultStatus::timeout;
			}

			if (ready < 0 || SocketHostPlatform::PendingError(handle) != 0) {
				return ResultStatus::noConnection;
			}
		}

		if (!SocketHostPlatform::SetBlocking(handle, true)) {
			return ResultStatus::noConnection;
		}

		return ResultStatus::ok;
	}
};
