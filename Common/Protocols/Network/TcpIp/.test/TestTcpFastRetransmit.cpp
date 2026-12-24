#include "TcpInterfaceTestSupport.h"
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Protocols/Network/TcpIp/TcpSegment.h>
#include <Protocols/Network/TcpIp/TcpSocket.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <array>
#include <cstddef>
#include <cstdio>
#include <span>


// Fast retransmit (RFC 5681 section 3.2). A loss in the middle of ten segments of 100 bytes: the receiver gets the other nine and answers each
// one with an ACK, so the sender sees duplicate ACKs. The first test is our sender against a scripted receiver that buffers what it gets. The
// second test is our sender against our receiver, once without TcpOutOfOrder and once with it. In both the clock does not move, so a retransmission
// that comes before any time has passed was not sent by a timer. The clock is the simulated one, and the link drops nothing unless a test asks.
using namespace InterfaceTest;


inline constexpr uint32 retransmitPeerIsn = 1000U;
inline constexpr uint16 retransmitSegmentBytes = 100U;
inline constexpr std::size_t retransmitSegments = 10U;
inline constexpr std::size_t retransmitLostIndex = 4U;


inline constexpr auto BuildRetransmitSender() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(1U, 16384U, 16384U).Statistics();
}


inline constexpr auto BuildRetransmitReceiver() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(1U, 16384U, 16384U).TcpListeners(1U).Statistics();
}


inline constexpr auto BuildRetransmitReceiverOutOfOrder() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(1U, 16384U, 16384U).TcpListeners(1U).TcpOutOfOrder(4U).Statistics();
}


using RetransmitSender = TcpIp::Interface<&BuildRetransmitSender>;
using RetransmitReceiver = TcpIp::Interface<&BuildRetransmitReceiver>;
using RetransmitReceiverOutOfOrder = TcpIp::Interface<&BuildRetransmitReceiverOutOfOrder>;


// The payload length of a data frame of ours with no options: the IPv4 total length less the two 20-byte headers.
static uint16 PayloadLength(std::span<const uint8> frame) {
	return static_cast<uint16>(ReadBe16(frame, 16U) - 40U);
}


// Scripted receiver: our sender sends ten segments of 100 bytes (the peer's MSS option is 100). Segment four is lost on its first sending. The
// receiver buffers the others and answers each with an ACK, so the segments after the hole give duplicate ACKs. Out: the retransmissions of the
// lost segment, the duplicate ACKs that had been sent when it came back, and the simulated times of the loss and of the retransmission.
static void ScriptedReceiverRun() {
	std::printf("scripted receiver\n");
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	RetransmitSender host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	TcpIp::TcpSocketSettings settings;
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	TcpIp::TcpSocket socket = OpenScripted(host, link, Endpoint{ addressB, peerPort }, macB, retransmitPeerIsn, 16384U, retransmitSegmentBytes, settings, localPort, localSequence);
	VHAL_CHECK(socket.IsValid());

	const uint32 firstByte = localSequence + 1U;
	std::array<uint8, retransmitSegments * retransmitSegmentBytes> payload{};
	for (std::size_t index = 0U; index < payload.size(); index++) {
		payload[index] = static_cast<uint8>(index);
	}

	std::size_t scanned = link.SentCount();
	VHAL_CHECK(host.SendTcp(socket, std::span<const uint8>(payload.data(), payload.size())).IsOk());
	std::array<uint32, retransmitSegments> transmissions{};
	std::array<bool, retransmitSegments> received{};
	std::size_t contiguous = 0U;
	uint32 lastAcknowledgment = 0U;
	uint32 duplicateAcknowledgments = 0U;
	uint32 lossTime = 0U;
	uint32 retransmitTime = 0U;
	uint32 duplicatesAtRetransmit = 0U;
	bool lostSeen = false;
	bool retransmitted = false;
	// The duplicate count and the time at which each frame of the sender was made: a Poll stamps the frames it adds, so a retransmission is
	// dated by the acknowledgment that caused it, not by the moment the test reads the log.
	std::array<uint32, 128U> duplicatesAt{};
	std::array<uint32, 128U> timeAt{};
	std::size_t stamped = scanned;
	auto stampNewFrames = [&]() {
		for (; stamped < link.SentCount(); stamped++) {
			duplicatesAt[stamped] = duplicateAcknowledgments;
			timeAt[stamped] = simulatedNowMs;
		}
	};

	host.Poll();
	stampNewFrames();
	for (std::size_t steps = 0U; steps < 200U && contiguous < retransmitSegments; steps++) {
		if (scanned == link.SentCount()) {
			break;
		}

		std::span<const uint8> frame = link.SentFrame(scanned);
		std::size_t frameIndex = scanned;
		scanned++;
		if (!SentIsTcp(link, frameIndex) || PayloadLength(frame) == 0U) {
			host.Poll();
			stampNewFrames();
			continue;
		}

		uint32 sequence = SentSequence(link, frameIndex);
		std::size_t index = static_cast<std::size_t>((sequence - firstByte) / retransmitSegmentBytes);
		transmissions[index]++;
		if (index == retransmitLostIndex && transmissions[index] == 1U) {
			lostSeen = true;
			lossTime = timeAt[frameIndex];
			host.Poll();
			stampNewFrames();
			continue;
		}

		if (index == retransmitLostIndex && transmissions[index] == 2U) {
			retransmitted = true;
			retransmitTime = timeAt[frameIndex];
			duplicatesAtRetransmit = duplicatesAt[frameIndex];
		}

		received[index] = true;
		while (contiguous < retransmitSegments && received[contiguous]) {
			contiguous++;
		}

		uint32 acknowledgment = firstByte + static_cast<uint32>(contiguous * retransmitSegmentBytes);
		if (acknowledgment == lastAcknowledgment) {
			duplicateAcknowledgments++;
		}

		lastAcknowledgment = acknowledgment;
		static_cast<void>(link.Inject(PeerFrame(Endpoint{ addressB, peerPort }, macB, macA, addressA, localPort, retransmitPeerIsn + 1U, acknowledgment, tcpAck, 16384U).View()));
		host.Poll();
		stampNewFrames();
	}

	VHAL_CHECK(lostSeen);
	VHAL_CHECK(retransmitted);
	VHAL_CHECK_EQ(contiguous, retransmitSegments);
	VHAL_CHECK_EQ(transmissions[retransmitLostIndex], 2U);
	VHAL_CHECK_EQ(duplicatesAtRetransmit, 3U);
	VHAL_CHECK_EQ(retransmitTime, lossTime);
	VHAL_CHECK_EQ(host.GetTcpStatistics().segmentsRetransmitted, 1U);
}


// The link of the sender in the two-stack run. The fifth data frame that the sender sends is lost on the wire, and the others go through. The
// frame is logged by the sent log as usual, so the test sees the loss as the sender did.
class DropFifthDataLink : public SimulatedLink {
public:
	explicit DropFifthDataLink(MacAddress address) : SimulatedLink(address) {
	}


	// The sequence number of the lost frame, or 0 before the loss.
	uint32 LostSequence() const {
		return lostSequence;
	}


	ResultStatus SendFrame(std::span<const uint8> frame) override {
		if (IsDataFrame(frame)) {
			dataFrames++;
			if (dataFrames == retransmitLostIndex + 1U) {
				lostSequence = ReadBe32(frame, 38U);
				DropNextSent();
			}
		}

		return SimulatedLink::SendFrame(frame);
	}


private:
	std::size_t dataFrames = 0U;
	uint32 lostSequence = 0U;


	// A frame of ours that carries TCP data, with no options in the IPv4 header.
	static bool IsDataFrame(std::span<const uint8> frame) {
		return frame.size() > 54U && EtherTypeOf(frame) == 0x0800U && frame[23] == 6U && ReadBe16(frame, 16U) > 40U;
	}
};


// The two-stack run: the sender sends 14600 bytes, which is ten segments of 1460 bytes, and the fifth segment is lost. The receiver reads what
// arrives at once. Out: whether all bytes arrived, the sender's retransmissions, how many times the lost segment was sent, and the simulated
// time from its loss to its retransmission.
struct TwoStackResult {
	bool complete = false;
	uint32 retransmitted = 0U;
	std::size_t lostSegmentSends = 0U;
	uint32 lossToRetransmitMs = 0U;
	uint32 receiverDuplicateAcks = 0U;
};


template <typename ReceiverType>
static TwoStackResult TwoStackTransfer() {
	TwoStackResult result;
	simulatedNowMs = 1000U;
	DropFifthDataLink senderLink(macB);
	SimulatedLink receiverLink(macA);
	SimulatedLink::Connect(senderLink, receiverLink);
	RetransmitSender sender(senderLink);
	ReceiverType receiver(receiverLink);
	VHAL_CHECK_EQ(sender.SetAddress(addressB, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK_EQ(receiver.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	Result<TcpIp::TcpListener> listener = receiver.ListenTcp(peerPort);
	VHAL_CHECK(listener.IsOk());
	Result<TcpIp::TcpSocket> connected = sender.ConnectTcp(Endpoint{ addressA, peerPort }, TcpIp::TcpSocketSettings{});
	VHAL_CHECK(connected.IsOk());

	TcpIp::TcpSocket accepted{};
	for (std::size_t steps = 0U; steps < 200U && !accepted.IsValid(); steps++) {
		simulatedNowMs++;
		sender.Poll();
		receiver.Poll();
		Result<TcpIp::TcpSocket> next = receiver.AcceptTcp(listener.Value());
		if (next.IsOk()) {
			accepted = next.Value();
		}
	}

	VHAL_CHECK(accepted.IsValid());
	std::array<uint8, 14600U> payload{};
	for (std::size_t index = 0U; index < payload.size(); index++) {
		payload[index] = static_cast<uint8>(index * 7U);
	}

	std::size_t scanned = senderLink.SentCount();
	std::size_t receiverScanned = receiverLink.SentCount();
	uint32 previousAcknowledgment = 0U;
	uint16 previousWindow = 0U;
	bool haveAcknowledgment = false;
	VHAL_CHECK(sender.SendTcp(connected.Value(), std::span<const uint8>(payload.data(), payload.size())).IsOk());
	uint32 lossTime = 0U;
	std::size_t lostSends = 0U;
	std::array<uint8, 16384U> buffer{};
	std::size_t total = 0U;
	for (std::size_t steps = 0U; steps < 4000U && total < payload.size(); steps++) {
		simulatedNowMs++;
		sender.Poll();
		receiver.Poll();
		for (; scanned < senderLink.SentCount(); scanned++) {
			if (!SentIsTcp(senderLink, scanned) || PayloadLength(senderLink.SentFrame(scanned)) == 0U) {
				continue;
			}

			uint32 sequence = SentSequence(senderLink, scanned);
			if (sequence != senderLink.LostSequence()) {
				continue;
			}

			lostSends++;
			if (lostSends == 1U) {
				lossTime = simulatedNowMs;
			} else {
				result.lossToRetransmitMs = simulatedNowMs - lossTime;
			}
		}

		Result<uint32> got = receiver.ReceiveTcp(accepted, std::span<uint8>(buffer.data(), buffer.size()));
		if (got.IsOk()) {
			total += got.Value();
		}

		// The receiver's pure ACKs that repeat the last acknowledgment and window are duplicate ACKs (RFC 5681 section 2).
		for (; receiverScanned < receiverLink.SentCount(); receiverScanned++) {
			if (!SentIsTcp(receiverLink, receiverScanned) || PayloadLength(receiverLink.SentFrame(receiverScanned)) != 0U || SentFlags(receiverLink, receiverScanned) != tcpAck) {
				continue;
			}

			uint32 acknowledgment = SentAcknowledgment(receiverLink, receiverScanned);
			uint16 window = SentWindow(receiverLink, receiverScanned);
			if (haveAcknowledgment && acknowledgment == previousAcknowledgment && window == previousWindow) {
				result.receiverDuplicateAcks++;
			}

			haveAcknowledgment = true;
			previousAcknowledgment = acknowledgment;
			previousWindow = window;
		}
	}

	result.complete = total == payload.size();
	result.retransmitted = sender.GetTcpStatistics().segmentsRetransmitted;
	result.lostSegmentSends = lostSends;
	return result;
}


// The sender with TcpOutOfOrder at the receiver keeps the nine segments after the hole, so the one retransmission completes the transfer.
static void TwoStacksWithOutOfOrderReceiver() {
	std::printf("two stacks, receiver with TcpOutOfOrder\n");
	TwoStackResult result = TwoStackTransfer<RetransmitReceiverOutOfOrder>();
	std::printf("  retransmitted segments: %u, sends of the lost segment: %zu, loss to retransmission: %u ms, receiver duplicate ACKs: %u\n", static_cast<unsigned>(result.retransmitted), result.lostSegmentSends, static_cast<unsigned>(result.lossToRetransmitMs), static_cast<unsigned>(result.receiverDuplicateAcks));
	VHAL_CHECK(result.complete);
	VHAL_CHECK_EQ(result.lostSegmentSends, 2U);
	VHAL_CHECK_EQ(result.retransmitted, 1U);
	VHAL_CHECK(result.lossToRetransmitMs < 100U);
}


// Without TcpOutOfOrder the receiver drops the segments after the hole, so the sender sends them again after the cumulative acknowledgment.
// The transfer still completes; the retransmissions are counted and printed.
static void TwoStacksWithoutOutOfOrderReceiver() {
	std::printf("two stacks, receiver without TcpOutOfOrder\n");
	TwoStackResult result = TwoStackTransfer<RetransmitReceiver>();
	std::printf("  retransmitted segments: %u, sends of the lost segment: %zu, loss to retransmission: %u ms, receiver duplicate ACKs: %u\n", static_cast<unsigned>(result.retransmitted), result.lostSegmentSends, static_cast<unsigned>(result.lossToRetransmitMs), static_cast<unsigned>(result.receiverDuplicateAcks));
	VHAL_CHECK(result.complete);
	VHAL_CHECK_EQ(result.lostSegmentSends, 2U);
	VHAL_CHECK(result.retransmitted >= 1U);
}


int main() {
	ScriptedReceiverRun();
	TwoStacksWithOutOfOrderReceiver();
	TwoStacksWithoutOutOfOrderReceiver();
	return VhalCheck::Finish("TestTcpFastRetransmit");
}
