#pragma once
// The types of the UDP module of the interface (stage 1b-2): the handle of an open socket, the datagram that ReceiveFrom returns, and the
// counters of the module. The module exists only when the builder has Udp(), and its counters only with Statistics() too.
#include <Adapter/Utilities/NetworkTypes.h>
#include <Utilities/DataTypes.h>


namespace TcpIp {


// A handle to an open UDP socket of the interface: the slot the socket is in, and the generation the slot had when the socket was opened. A slot
// gets a new generation each time it is opened, so the handle of a closed socket is refused. Generation 0 is never a live socket, so a default
// handle is invalid.
struct UdpSocket {
	uint8 index = 0U;
	uint16 generation = 0U;


	constexpr bool IsValid() const {
		return generation != 0U;
	}
};


// A datagram that ReceiveFrom returns. size is the number of bytes copied into the buffer: when truncated is set, it is the buffer's size and
// the rest of the datagram is dropped, as UDP does (RFC 768).
struct UdpDatagram {
	uint32 size = 0U;
	Endpoint from;
	bool truncated = false;
};


// The counters of the UDP module. A datagramsReceived counts each UDP datagram that reaches the module, before its checks.
struct UdpStatistics {
	uint32 datagramsReceived = 0U;
	uint32 datagramsDroppedQueueFull = 0U;
	uint32 datagramsBadChecksum = 0U;
	uint32 portUnreachableSent = 0U;
	uint32 portUnreachableSuppressed = 0U;
	uint32 multicastNotJoined = 0U;
};


// The empty counters of an interface without Statistics() or without Udp().
struct NoUdpStatistics {
};


}
