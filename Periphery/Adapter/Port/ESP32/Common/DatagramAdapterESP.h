#pragma once
#include <Adapter/DatagramAdapter.h>
#include <Adapter/Port/ESP32/Common/SocketAdapterESP.h>
#include <cerrno>
#include <cstring>
#include <span>


// An unconnected UDP socket on the ESP-IDF lwIP stack. The stack must be started, as for SocketAdapterESP.
//
// ReceiveFrom() uses lwip_recvmsg(), not lwip_recvfrom(): lwip_recvfrom() returns the copied length and gives no sign of
// a datagram that was cut short, while lwip_recvmsg() returns the full datagram length and sets MSG_TRUNC.
//
// The lwip_* names are used on purpose, as in SocketAdapterESP.h.
class DatagramAdapterESP : public DatagramAdapter {
private:
	int socketHandle = -1;


public:
	DatagramAdapterESP() = default;

	DatagramAdapterESP(const DatagramAdapterESP&) = delete;
	DatagramAdapterESP& operator=(const DatagramAdapterESP&) = delete;

	// A socket that was never set up through SetParameters() can still be open, so it is closed here too.
	~DatagramAdapterESP() {
		if (peripheryState == PeripheryState::initialized) {
			Deinitialization();
		} else {
			Close();
		}
	}


	// Closes the socket, then marks the adapter deinitialized. The lwIP stack and the link stay up.
	ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		Close();
		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}


	// The receive limit is applied to the socket at once, so a change takes effect at the next ReceiveFrom().
	void SetIoTimeout(uint32 val) override {
		DatagramAdapter::SetIoTimeout(val);
		if (socketHandle >= 0) {
			SetReceiveTimeout(socketHandle);
		}
	}


	ResultStatus SendTo(const Endpoint& to, std::span<const uint8> data) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (socketHandle < 0) {
			return ResultStatus::noConnection;
		}

		sockaddr_in peer = LwipAddressOf(to);
		uint32 size = static_cast<uint32>(data.size());
		ssize_t sent = lwip_sendto(socketHandle, data.data(), size, 0,
			reinterpret_cast<const sockaddr *>(&peer), sizeof(peer));
		if (sent < 0 || static_cast<uint32>(sent) != size) {
			return ResultStatus::writeError;
		}

		return ResultStatus::ok;
	}


	Result<Datagram> ReceiveFrom(std::span<uint8> buffer) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (socketHandle < 0) {
			return ResultStatus::noConnection;
		}

		if (buffer.empty()) {
			return ResultStatus::invalidParameter;
		}

		// A zero I/O timeout cannot be SO_RCVTIMEO, which lwIP reads as "wait forever", so it is MSG_DONTWAIT on this call.
		iovec vector = {};
		vector.iov_base = buffer.data();
		vector.iov_len = buffer.size();

		sockaddr_in from = {};
		msghdr message = {};
		message.msg_name = &from;
		message.msg_namelen = sizeof(from);
		message.msg_iov = &vector;
		message.msg_iovlen = 1;

		int flags = (ioTimeout == 0) ? MSG_DONTWAIT : 0;
		ssize_t received = lwip_recvmsg(socketHandle, &message, flags);
		if (received < 0) {
			if (errno == EAGAIN || errno == EWOULDBLOCK) {
				return ResultStatus::timeout;
			}

			return ResultStatus::readError;
		}

		// lwip_recvmsg() returns the whole datagram length; only the buffer size is copied.
		size_t datagramSize = static_cast<size_t>(received);
		Datagram datagram;
		datagram.size = static_cast<uint32>((datagramSize < buffer.size()) ? datagramSize : buffer.size());
		datagram.from = LwipEndpointOf(from);
		datagram.truncated = (message.msg_flags & MSG_TRUNC) != 0;
		return datagram;
	}


	ResultStatus JoinMulticast(Ipv4Address group) override {
		return ChangeMembership(group, IP_ADD_MEMBERSHIP);
	}


	ResultStatus LeaveMulticast(Ipv4Address group) override {
		return ChangeMembership(group, IP_DROP_MEMBERSHIP);
	}


	Result<uint16> GetLocalPort() override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (socketHandle < 0) {
			return ResultStatus::noConnection;
		}

		sockaddr_in address = {};
		socklen_t length = sizeof(address);
		if (lwip_getsockname(socketHandle, reinterpret_cast<sockaddr *>(&address), &length) != 0) {
			return ResultStatus::noConnection;
		}

		return LwipEndpointOf(address).port;
	}


	ResultStatus Close() override {
		if (socketHandle >= 0) {
			lwip_close(socketHandle);
			socketHandle = -1;
		}

		return ResultStatus::ok;
	}


protected:
	ResultStatus Initialization() override {
		ResultStatus status = BeforeInitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		// Any lwIP call before the stack is started resets the chip, so the check comes first.
		if (!LwipStackStarted()) {
			return ResultStatus::noInit;
		}

		Close();
		int handle = lwip_socket(AF_INET, SOCK_DGRAM, 0);
		if (handle < 0) {
			return ResultStatus::noConnection;
		}

		int one = 1;
		lwip_setsockopt(handle, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
		if (parameters.broadcast) {
			lwip_setsockopt(handle, SOL_SOCKET, SO_BROADCAST, &one, sizeof(one));
		}

		// The wildcard address receives on every interface, which is what a multicast group needs.
		sockaddr_in address = LwipAddressOf(Endpoint{ Ipv4Address(), parameters.localPort });
		if (lwip_bind(handle, reinterpret_cast<const sockaddr *>(&address), sizeof(address)) != 0) {
			lwip_close(handle);
			return ResultStatus::noConnection;
		}

		socketHandle = handle;
		SetReceiveTimeout(handle);
		return AfterInitialization();
	}


private:
	// SO_RCVTIMEO takes a timeval. A zero limit means "wait forever", which the zero I/O timeout avoids by MSG_DONTWAIT.
	void SetReceiveTimeout(int handle) {
		timeval limit = {};
		limit.tv_sec = static_cast<time_t>(ioTimeout / 1000U);
		limit.tv_usec = static_cast<suseconds_t>((ioTimeout % 1000U) * 1000U);
		lwip_setsockopt(handle, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof(limit));
	}


	// A multicast group is an address from 224.0.0.0 to 239.255.255.255.
	ResultStatus ChangeMembership(Ipv4Address group, int option) {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (socketHandle < 0) {
			return ResultStatus::noConnection;
		}

		if ((group.bytes[0] & 0xF0U) != 0xE0U) {
			return ResultStatus::invalidParameter;
		}

		// The zero interface address lets the stack choose the interface.
		ip_mreq request = {};
		std::memcpy(&request.imr_multiaddr, group.bytes, Ipv4Address::size);
		if (lwip_setsockopt(socketHandle, IPPROTO_IP, option, &request, sizeof(request)) != 0) {
			return ResultStatus::noConnection;
		}

		return ResultStatus::ok;
	}

};
