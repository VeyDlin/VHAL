#pragma once
// The shared parts of the DHCP tests: the interface with UDP and statistics on the simulated wire, a random function that returns the values
// the test queued (and 1000 after them, which makes the retransmission jitter zero), the event log, and the readers of the fields of a frame.
#include "DhcpVectors.h"
#include "InterfaceTestSupport.h"
#include <Protocols/Network/TcpIp/DhcpClient.h>
#include <Protocols/Network/TcpIp/DhcpMessage.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Utilities/DataTypes.h>
#include <array>
#include <cstddef>
#include <span>


namespace DhcpTest {


// The interface of the client tests: one UDP socket for the client's port, and the statistics that the client counts into.
inline constexpr auto BuildDhcpInterface() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Udp(2U).Dhcp().Statistics();
}


using DhcpInterface = TcpIp::Interface<&BuildDhcpInterface>;
using DhcpClientType = TcpIp::DhcpClient<DhcpInterface>;
namespace Vectors = TcpIp::DhcpVectors;


// The values that the client's random function returns, in order. The client draws the transaction identifier at the start of an exchange and
// the retransmission jitter after each send, so a test queues what it needs. After the queue is used up the function returns 1000, so the
// jitter is zero by default.
inline std::array<uint32, 16> randomValues{};
inline std::size_t randomQueued = 0U;
inline std::size_t randomUsed = 0U;


inline void ResetRandom() {
	randomQueued = 0U;
	randomUsed = 0U;
}


inline void QueueRandom(uint32 value) {
	randomValues[randomQueued] = value;
	randomQueued++;
}


inline uint32 NextRandom() {
	if (randomUsed < randomQueued) {
		uint32 value = randomValues[randomUsed];
		randomUsed++;
		return value;
	}

	return 1000U;
}


// The events of the client, in order.
inline std::array<TcpIp::DhcpEvent, 8> eventLog{};
inline std::size_t eventCount = 0U;


inline void ResetEvents() {
	eventCount = 0U;
}


inline void RecordEvent(TcpIp::DhcpEvent event) {
	if (eventCount < eventLog.size()) {
		eventLog[eventCount] = event;
		eventCount++;
	}
}


// One step of the system: the interface takes the frames that waited, then the client takes its replies and runs its timers.
inline void Step(DhcpInterface& networkInterface, DhcpClientType& client) {
	networkInterface.Poll();
	client.Poll();
}


// The transaction identifier of a frame: the BOOTP xid, at byte 4 of the DHCP message, which starts after the 42 bytes of headers.
inline uint32 TransactionOf(std::span<const uint8> frame) {
	return ByteOrderCodec::Get<uint32, ByteOrder::big>(frame, 46U);
}


// The message type of a frame (option 53), or 0 when the frame does not decode as a DHCP message.
inline uint8 MessageTypeOf(std::span<const uint8> frame) {
	Result<TcpIp::DhcpMessage> decoded = TcpIp::DhcpMessage::Decode(frame.subspan(42U));
	if (decoded.IsErr()) {
		return 0U;
	}

	std::span<const uint8> value;
	if (!decoded.Value().options.Find(TcpIp::DhcpOptionCode::messageType, value)) {
		return 0U;
	}

	return value[0];
}


// The IPv4 destination of a frame, from bytes 30 to 33.
inline Ipv4Address IpDestinationOf(std::span<const uint8> frame) {
	return Ipv4Address(frame[30], frame[31], frame[32], frame[33]);
}


// The client address (ciaddr) of a DHCP frame, from bytes 54 to 57: the DHCP message starts at 42, and ciaddr is at offset 12 of it.
inline Ipv4Address ClientAddressOf(std::span<const uint8> frame) {
	return Ipv4Address(frame[54], frame[55], frame[56], frame[57]);
}


}
