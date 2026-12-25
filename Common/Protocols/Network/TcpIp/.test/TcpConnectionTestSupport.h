#pragma once
// The support of the connection tests. A Harness holds one TcpConnection with its two rings, and a clock that the test moves. Take
// returns the segments the connection sends now, with a copy of their data, in the order the interface would send them. A Peer builds the
// segments of the other side with the sequence numbers that the test gives. The tests write their expected values by hand, so nothing here
// computes an expected value from the connection.
#include <VhalCheck.h>
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/TcpConnection.h>
#include <Protocols/Network/TcpIp/TcpSegment.h>
#include <Protocols/Network/TcpIp/TcpSocket.h>
#include <Utilities/DataTypes.h>
#include <cstddef>
#include <deque>
#include <Utilities/Result/Result.h>
#include <span>
#include <string>
#include <string_view>
#include <vector>


namespace TcpConnectionTest {


// The endpoints of the tests: our side is 10.0.0.2 port 40000, the peer is 10.0.0.1 port 80.
inline constexpr Endpoint ourEndpoint{ Ipv4Address(10, 0, 0, 2), 40000 };
inline constexpr Endpoint peerEndpoint{ Ipv4Address(10, 0, 0, 1), 80 };

// The limits of the tests: a minimum retransmission timeout of 200 ms, a maximum segment lifetime of 30 s and a give-up time of 100 s.
inline constexpr TcpIp::TcpConnection::TcpLimits testLimits{ 200U, 30000U, 100000U };

// The size of each ring of the tests, and the segment size that our side announces in its SYN.
inline constexpr std::size_t ringBytes = 2048U;
inline constexpr uint16 ownSegmentBytes = 1460U;


// A segment that the connection sent, with a copy of its data, and whether it was a retransmission.
struct Taken {
	TcpIp::TcpSegment header;
	std::vector<uint8> data;
	bool retransmission = false;
};


// One TcpConnection with its memory and its clock. The test sets now before it calls the connection, as the runner of the interface would.
template <std::size_t OutOfOrderRanges>
class BasicHarness {
public:
	TcpIp::BasicTcpConnection<OutOfOrderRanges> connection;
	TcpIp::TcpConnection::TcpLimits limits = testLimits;
	uint32 now = 0U;


private:
	std::vector<uint8> sendMemory;
	std::vector<uint8> receiveMemory;


public:
	explicit BasicHarness(std::size_t ringSize = ringBytes) : sendMemory(ringSize), receiveMemory(ringSize) {}


	// Attaches the memory and opens an active connection from local to remote with the given initial sequence number. The default endpoints
	// are ours and the peer's; a loopback test opens the other side with them swapped.
	void Open(uint32 initialSequence, const TcpIp::TcpSocketSettings& settings = TcpIp::TcpSocketSettings(), Endpoint local = ourEndpoint, Endpoint remote = peerEndpoint, uint16 segmentBytes = ownSegmentBytes) {
		connection.Attach(sendMemory, receiveMemory);
		connection.OpenActive(local, remote, initialSequence, segmentBytes, settings, limits, now);
	}


	// Attaches the memory and opens a passive connection for the peer's SYN, as a listener does (TcpConnection::OpenPassive).
	void OpenPassive(const TcpIp::TcpSegment& syn, uint32 initialSequence, Endpoint local = ourEndpoint, Endpoint remote = peerEndpoint) {
		connection.Attach(sendMemory, receiveMemory);
		connection.OpenPassive(local, remote, initialSequence, syn, ownSegmentBytes, TcpIp::TcpSocketSettings(), limits, now);
	}


	// Takes every segment that is due now, as the interface does in Poll: the timers first, then NextSegment, CopyData and Sent once the link
	// took the segment. The loop has a bound, so a connection that offers the same segment again and again stops the test instead of the
	// test runner.
	std::vector<Taken> Take() {
		std::vector<Taken> taken;
		connection.RunTimers(now);
		TcpIp::TcpConnection::TcpOutgoing outgoing;
		for (int count = 0; count < 64 && connection.NextSegment(now, outgoing); count++) {
			Taken item;
			item.header = outgoing.header;
			item.retransmission = outgoing.retransmission;
			item.data.resize(outgoing.dataLength);
			std::size_t copied = connection.CopyData(outgoing, item.data);
			VHAL_CHECK_EQ(copied, static_cast<std::size_t>(outgoing.dataLength));
			connection.Sent(outgoing, now);
			taken.push_back(item);
		}

		return taken;
	}


	// Delivers a segment that the peer sent, at the current time.
	bool Deliver(const TcpIp::TcpSegment& segment, TcpIp::TcpSegment& reset) {
		return connection.Arrive(segment, now, reset);
	}


	// Gives text to the send buffer, as the application does with Send.
	Result<uint32> Write(std::string_view text) {
		std::vector<uint8> bytes;
		for (char character : text) {
			bytes.push_back(static_cast<uint8>(character));
		}

		return connection.Send(bytes);
	}


	// Reads the received bytes into a string.
	std::string Read(std::size_t maximum) {
		std::vector<uint8> buffer(maximum);
		Result<uint32> received = connection.Receive(buffer);
		if (received.IsErr()) {
			return std::string();
		}

		return std::string(buffer.begin(), buffer.begin() + static_cast<std::ptrdiff_t>(received.Value()));
	}
};


// The harness of a connection without out-of-order text, the one of the tests that predate the option.
using Harness = BasicHarness<0U>;


// The other side of a connection. It builds the segments that it sends to us; the payloads are kept in the peer, so a segment's data stays
// valid while the peer lives.
class Peer {
public:
	std::deque<std::vector<uint8>> payloads;


	// A segment from the peer with the given flags, sequence and acknowledgment numbers, window and text. A maximumSegmentSize of zero leaves
	// the MSS option out.
	TcpIp::TcpSegment Segment(uint8 flags, uint32 sequence, uint32 acknowledgment, std::string_view text = std::string_view(), uint16 window = 8192U, uint16 maximumSegmentSize = 0U) {
		std::vector<uint8> payload;
		for (char character : text) {
			payload.push_back(static_cast<uint8>(character));
		}

		payloads.push_back(payload);
		TcpIp::TcpSegment segment;
		segment.sourcePort = peerEndpoint.port;
		segment.destinationPort = ourEndpoint.port;
		segment.sequence = sequence;
		segment.acknowledgment = acknowledgment;
		segment.flags = flags;
		segment.window = window;
		segment.maximumSegmentSize = maximumSegmentSize;
		segment.data = std::span<const uint8>(payloads.back());
		return segment;
	}
};


// The text of a taken segment, for the comparisons of the tests.
inline std::string TextOf(const Taken& taken) {
	return std::string(taken.data.begin(), taken.data.end());
}


}
