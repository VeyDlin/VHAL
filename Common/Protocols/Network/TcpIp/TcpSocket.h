#pragma once
// The types of the TCP module of the interface: the handle of an open connection, the handle of a listener, its states of RFC 9293 section
// 3.3.2, the settings a caller gives at open, the status that a caller reads, and the counters of the module. A handle is valid while its slot
// still holds the generation it was given, as UdpSocket does, so the handle of a closed connection is refused.
#include <Adapter/Utilities/NetworkTypes.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>


namespace TcpIp {


// A handle to an open TCP connection of the interface: the slot the connection is in, and the generation the slot had when the connection
// was opened. Generation 0 is never a live connection, so a default handle is invalid.
// Two limits are kept, as UdpSocket keeps them. A handle belongs to the interface that gave it: another interface cannot tell it from its own,
// so a handle given to another interface can reach a connection of that interface with the same index and generation. The generation has 16
// bits and moves twice for each connection of a slot (at the open and at the release), so a stale handle that is kept while 32768 connections
// of its slot come and go can name a new one.
struct TcpSocket {
	uint8 index = 0U;
	uint16 generation = 0U;


	constexpr bool IsValid() const {
		return generation != 0U;
	}


	bool operator==(const TcpSocket& other) const = default;
};


// A handle to a listener of the interface (ListenTcp): the listener slot and the generation it had when it was opened. Generation 0 is never a
// live listener, so a default handle is invalid. A handle is refused with notExist once its listener is closed.
struct TcpListener {
	uint8 index = 0U;
	uint16 generation = 0U;


	constexpr bool IsValid() const {
		return generation != 0U;
	}
};


// The settings of a listener. backlog is the number of its connections that nobody has accepted yet, half open and established together, at
// least 1. handshakeTimeoutMs is the time that a half-open connection waits for the peer's ACK before it ends with connectionTimedOut; it is
// 10 seconds by default, and not the 3 minutes of an active open, since a few SYNs without an answer must not hold a server for minutes (RFC
// 4987 section 3.4 names the timer). It is at least 1 and at most MaximumTcpIntervalMs. noDelay and keepAliveMs are given to every connection of
// the listener, as the same settings of an active open. SYN cookies are not built. A connection that is established and that nobody accepts keeps
// its place of the backlog until it is accepted, fails or its peer resets it. An application that listens calls AcceptTcp regularly; with
// keepAliveMs a peer that vanished is noticed, so that its place is freed. sendBytes and receiveBytes are the rings of each accepted connection,
// as TcpSocketSettings gives them for an active open.
struct TcpListenerSettings {
	uint8 backlog = 2U;
	uint32 handshakeTimeoutMs = 10000U;
	bool noDelay = false;
	uint32 keepAliveMs = 0U;
	uint32 sendBytes = 0U;
	uint32 receiveBytes = 0U;
};


// The largest interval, in milliseconds, that a timer of the TCP module takes: the give-up time, the connect timeout and the keep-alive.
// Ticks::Elapsed reports an interval only at a poll that comes before the 32-bit counter wraps, which is 2^32 minus the interval after its
// start. Below 2^31 the poll has at least 2^31 ms of room. The largest maximum segment lifetime is half of it, so that 2 MSL fits in 32 bits.
inline constexpr uint32 MaximumTcpIntervalMs = 0x7FFFFFFFU;


// The states of a connection, in the order of the diagram of RFC 9293 section 3.3.2 (figure 5). closed is the state of a free slot and of
// a connection that has ended; timeWait is the state of a connection that closed last (RFC 9293 section 3.6.1).
enum class TcpState : uint8 {
	closed,
	synSent,
	synReceived,
	established,
	finWait1,
	finWait2,
	closeWait,
	closing,
	lastAck,
	timeWait
};


// The settings that a caller gives when it opens a connection. noDelay turns off the Nagle algorithm (RFC 1122 section 4.2.3.4). The
// connect timeout is the time a SYN may stay unanswered before the connection fails with connectionTimedOut. RFC 1122 section 4.2.3.5
// asks for at least three minutes for a SYN, which is the default; a caller may set less, and then it closes sooner. keepAliveMs is the
// idle time before the first keep-alive probe (RFC 1122 section 4.2.3.6), and 0 turns keep-alive off. The connect timeout and keepAliveMs are at
// most MaximumTcpIntervalMs; ConnectTcp refuses a larger value with invalidParameter. localPort is the local port that the
// caller asks for (the local port of OPEN, RFC 9293 section 3.9.1); 0 lets the interface choose one (RFC 6056 section 3.3.3).
// sendBytes and receiveBytes are the sizes of the send ring and the receive ring of the connection. 0 takes the size that the builder gives
// (Tcp()). Any other value needs TcpBuffersFromAllocator(), and then it is 536 to 65535 bytes, any value in that range, odd ones included; without
// that option a value other than 0 is refused with notSupported, since the rings are the builder's. A size that the allocator cannot give is
// refused with outOfMemory by ConnectTcp.
struct TcpSocketSettings {
	bool noDelay = false;
	uint32 connectTimeoutMs = 180000U;
	uint32 keepAliveMs = 0U;
	uint16 localPort = 0U;
	uint32 sendBytes = 0U;
	uint32 receiveBytes = 0U;
};


// What a caller reads of a connection. state is the state of RFC 9293 section 3.3.2. error is the error that failed the connection, or ok
// when none did; a connection with an error keeps its slot until the caller closes it. readable is the number of bytes that Receive
// returns now, and writable the number of bytes that Send accepts now. peerClosed is set when the peer's FIN has been taken. peer is the
// remote endpoint and localPort the local port, which the open chose or the caller gave.
struct TcpStatus {
	TcpState state = TcpState::closed;
	ResultStatus error = ResultStatus::ok;
	uint32 readable = 0U;
	uint32 writable = 0U;
	bool peerClosed = false;
	Endpoint peer;
	uint16 localPort = 0U;
};


// The counters of the TCP module. Each counts the segments of the module, not the frames of the link. segmentsSent counts each TCP segment that
// IPv4 takes, the resets included, so a segment that waits for an ARP reply counts as sent. resetsSent counts those of them that are resets.
// connectionsOpened counts the connections that ConnectTcp opened and the passive opens of the listeners; connectionsAccepted counts the
// connections that AcceptTcp handed out, and connectionsDropped the SYNs that found no room. The interface keeps them, not the connections, so a
// connection's own state does not grow for them.
struct TcpStatistics {
	uint32 connectionsOpened = 0U;
	uint32 connectionsFailed = 0U;
	uint32 segmentsSent = 0U;
	uint32 segmentsReceived = 0U;
	uint32 segmentsRetransmitted = 0U;
	uint32 segmentsDroppedBadChecksum = 0U;
	uint32 resetsSent = 0U;
	uint32 resetsReceived = 0U;
	uint32 connectionsAccepted = 0U;
	uint32 connectionsDropped = 0U;
};


// The empty counters of an interface without Statistics() or without Tcp().
struct NoTcpStatistics {
};


}
