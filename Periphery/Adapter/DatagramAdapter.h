#pragma once
#include "IAdapter.h"
#include <Adapter/Utilities/NetworkTypes.h>
#include <span>

#define VHAL_DATAGRAM_ADAPTER


// A UDP socket that is not connected to one peer. It binds a local port, sends to any endpoint, and receives from any
// sender. SocketAdapter's Udp protocol is connected to a single peer and cannot do that.
//
// Like SocketAdapter, the class is not a template: an external module with its own stack implements the same
// interface. The link must be up before SetParameters(), which binds the port.
class DatagramAdapter : public IAdapter {
public:
	struct Parameters {
		// The local port to bind. 0 asks the stack for a free port; GetLocalPort() reports which one it chose.
		uint16 localPort = 0;
		// Allows SendTo() to a broadcast address.
		bool broadcast = false;
	};


	struct Datagram {
		// The bytes copied into the buffer. When truncated is set, this is the buffer size, not the datagram size.
		uint32 size = 0;
		Endpoint from;
		// The datagram was larger than the buffer. The rest of it is dropped, as UDP does.
		bool truncated = false;
	};


protected:
	Parameters parameters;
	uint32 ioTimeout = 10000;


public:
	// Binds the local port with val. Closes the socket first.
	virtual ResultStatus SetParameters(Parameters val) {
		parameters = val;
		ResultStatus status = Initialization();
		if (status == ResultStatus::ok) {
			peripheryState = PeripheryState::initialized;
		}

		return status;
	}


	const Parameters& GetParameters() const {
		return parameters;
	}


	// Limit for one ReceiveFrom(), in milliseconds, as SocketAdapter::SetIoTimeout(). 0 makes ReceiveFrom() non-blocking.
	virtual void SetIoTimeout(uint32 val) {
		ioTimeout = val;
	}


	// Sends one datagram. A datagram is sent whole or not at all. Returns writeError when the stack accepted fewer bytes.
	virtual ResultStatus SendTo(const Endpoint& to, std::span<const uint8> data) = 0;


	// Receives one datagram into buffer. Returns timeout when nothing arrives within the I/O timeout.
	virtual Result<Datagram> ReceiveFrom(std::span<uint8> buffer) = 0;


	// Joins a multicast group, for example 224.0.0.251 for mDNS. Delivery depends on the network, so a successful join
	// does not promise that datagrams arrive.
	virtual ResultStatus JoinMulticast(Ipv4Address group) = 0;
	virtual ResultStatus LeaveMulticast(Ipv4Address group) = 0;


	// The local port the socket is bound to. Useful after SetParameters() with localPort 0.
	virtual Result<uint16> GetLocalPort() = 0;


	// Closes the socket. Until the next SetParameters(), SendTo() and ReceiveFrom() return noConnection.
	virtual ResultStatus Close() = 0;


protected:
	virtual ResultStatus Initialization() = 0;
};
