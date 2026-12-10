#pragma once
#include <Adapter/DatagramAdapter.h>
#include <Adapter/Port/Host/SocketHostPlatform.h>
#include <Utilities/Result/Result.h>
#include <cstring>
#include <span>

// HOST ONLY. This header is never built for a target: an unconnected UDP socket over the PC's sockets, Winsock2 on
// Windows and POSIX elsewhere. The host tests send and receive on 127.0.0.1 and join the mDNS group with it.
class DatagramAdapterHost : public DatagramAdapter {
private:
	SocketHostPlatform::Handle descriptor = SocketHostPlatform::InvalidHandle;


public:
	DatagramAdapterHost() = default;

	DatagramAdapterHost(const DatagramAdapterHost&) = delete;
	DatagramAdapterHost& operator=(const DatagramAdapterHost&) = delete;

	// A socket that was never set up through SetParameters() can still be open, so it is closed here too.
	~DatagramAdapterHost() {
		if (peripheryState == PeripheryState::initialized) {
			Deinitialization();
		} else {
			Close();
		}
	}


	// Closes the socket, then marks the adapter deinitialized.
	ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		Close();
		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}


	ResultStatus SendTo(const Endpoint& to, std::span<const uint8> data) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (!IsOpen()) {
			return ResultStatus::noConnection;
		}

		uint32 size = static_cast<uint32>(data.size());
		int sent = SocketHostPlatform::SendTo(descriptor, data.data(), size, SocketHostPlatform::ToSockaddr(to));
		if (sent < 0 || static_cast<uint32>(sent) != size) {
			return ResultStatus::writeError;
		}

		return ResultStatus::ok;
	}


	Result<Datagram> ReceiveFrom(std::span<uint8> buffer) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (!IsOpen()) {
			return ResultStatus::noConnection;
		}

		if (buffer.empty()) {
			return ResultStatus::invalidParameter;
		}

		// As in the stream adapter, select() carries the I/O timeout, and a zero limit only polls.
		int ready = SocketHostPlatform::WaitReady(descriptor, ioTimeout, false);
		if (ready == 0) {
			return ResultStatus::timeout;
		}

		if (ready < 0) {
			return ResultStatus::readError;
		}

		sockaddr_in from{};
		bool truncated = false;
		uint32 size = static_cast<uint32>(buffer.size());
		int count = SocketHostPlatform::ReceiveFrom(descriptor, buffer.data(), size, from, truncated);
		while (count < 0 && SocketHostPlatform::IsInterrupted(SocketHostPlatform::LastError())) {
			count = SocketHostPlatform::ReceiveFrom(descriptor, buffer.data(), size, from, truncated);
		}

		if (count < 0) {
			if (SocketHostPlatform::IsWouldBlock(SocketHostPlatform::LastError())) {
				return ResultStatus::timeout;
			}

			return ResultStatus::readError;
		}

		Datagram datagram;
		datagram.size = static_cast<uint32>(count);
		datagram.from = SocketHostPlatform::ToEndpoint(from);
		datagram.truncated = truncated;
		return datagram;
	}


	ResultStatus JoinMulticast(Ipv4Address group) override {
		return ChangeMembership(group, true);
	}


	ResultStatus LeaveMulticast(Ipv4Address group) override {
		return ChangeMembership(group, false);
	}


	Result<uint16> GetLocalPort() override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (!IsOpen()) {
			return ResultStatus::noConnection;
		}

		sockaddr_in address{};
		if (!SocketHostPlatform::GetSocketName(descriptor, address)) {
			return ResultStatus::noConnection;
		}

		return SocketHostPlatform::ToEndpoint(address).port;
	}


	ResultStatus Close() override {
		if (SocketHostPlatform::IsValid(descriptor)) {
			SocketHostPlatform::CloseSocket(descriptor);
			descriptor = SocketHostPlatform::InvalidHandle;
		}

		return ResultStatus::ok;
	}


protected:
	ResultStatus Initialization() override {
		ResultStatus status = BeforeInitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		Close();
		if (!SocketHostPlatform::Start()) {
			return ResultStatus::noConnection;
		}

		SocketHostPlatform::Handle handle = SocketHostPlatform::CreateDatagram();
		if (!SocketHostPlatform::IsValid(handle)) {
			return ResultStatus::noConnection;
		}

		SocketHostPlatform::SetReuseAddress(handle);
		if (parameters.broadcast) {
			int one = 1;
			SocketHostPlatform::SetOption(handle, SOL_SOCKET, SO_BROADCAST, &one, sizeof(one));
		}

		// The wildcard address receives on every interface, which is what a multicast group needs.
		sockaddr_in address = SocketHostPlatform::ToSockaddr(Endpoint{ Ipv4Address(), parameters.localPort });
		if (!SocketHostPlatform::Bind(handle, address)) {
			SocketHostPlatform::CloseSocket(handle);
			return ResultStatus::noConnection;
		}

		descriptor = handle;
		return AfterInitialization();
	}


private:
	bool IsOpen() const {
		return SocketHostPlatform::IsValid(descriptor);
	}


	// A multicast group is an address from 224.0.0.0 to 239.255.255.255. A join that the stack refuses is noConnection.
	ResultStatus ChangeMembership(Ipv4Address group, bool join) {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (!IsOpen()) {
			return ResultStatus::noConnection;
		}

		if ((group.bytes[0] & 0xF0U) != 0xE0U) {
			return ResultStatus::invalidParameter;
		}

		// The zero interface address lets the stack choose the interface.
		ip_mreq request{};
		std::memcpy(&request.imr_multiaddr, group.bytes, Ipv4Address::size);
		int name = join ? IP_ADD_MEMBERSHIP : IP_DROP_MEMBERSHIP;
		if (!SocketHostPlatform::SetOption(descriptor, IPPROTO_IP, name, &request, sizeof(request))) {
			return ResultStatus::noConnection;
		}

		return ResultStatus::ok;
	}
};
