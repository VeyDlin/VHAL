#include "FaultLink.h"
#include "SimulatedLink.h"
#include <VhalCheck.h>
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/EthernetLink.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <span>


// The faults of FaultLink. Every frame of these tests is 60 bytes and carries its number in bytes 14 and 15, so a test reads the order of
// the frames back from what the other end received. The expected orders are worked by hand in each test: a reorder with a rate of 1000 per
// thousand holds each frame until the next one, so the frames 1 to 4 arrive as 2, 1, 4, 3. Every rate of 1000 fires on every frame, and
// the seeded runs check that the same seed gives the same faults.

namespace FaultLinkTest {


inline constexpr MacAddress macA{ { 0x02, 0x00, 0x00, 0x00, 0x00, 0x0A } };
inline constexpr MacAddress macB{ { 0x02, 0x00, 0x00, 0x00, 0x00, 0x0B } };
inline constexpr std::size_t frameSize = 60U;
inline constexpr std::size_t indexOffset = 14U;
inline constexpr std::size_t maximumReceived = 256U;


using FrameBytes = std::array<uint8, frameSize>;
using IndexList = std::array<uint16, maximumReceived>;


// A frame of 60 bytes: the MAC addresses, an EtherType the link does not read, the index in bytes 14 and 15, and a payload of the index.
inline FrameBytes MakeFrame(uint16 index) {
	FrameBytes frame{};
	std::copy(macB.bytes, macB.bytes + MacAddress::size, frame.begin());
	std::copy(macA.bytes, macA.bytes + MacAddress::size, frame.begin() + 6);
	frame[12] = 0x88;
	frame[13] = 0xB5;
	frame[indexOffset] = static_cast<uint8>(index >> 8U);
	frame[indexOffset + 1] = static_cast<uint8>(index & 0xFFU);
	for (std::size_t offset = indexOffset + 2U; offset < frameSize; offset++) {
		frame[offset] = static_cast<uint8>(index + offset);
	}

	return frame;
}


// The index that a frame carries in bytes 14 and 15.
inline uint16 IndexOf(std::span<const uint8> frame) {
	return static_cast<uint16>((static_cast<uint16>(frame[indexOffset]) << 8U) | static_cast<uint16>(frame[indexOffset + 1]));
}


// The number of bits in which two frames of the same size differ.
inline std::size_t DifferentBits(const FrameBytes& expected, std::span<const uint8> actual) {
	std::size_t bits = 0U;
	for (std::size_t offset = 0U; offset < frameSize; offset++) {
		bits += static_cast<std::size_t>(std::popcount(static_cast<uint8>(expected[offset] ^ actual[offset])));
	}

	return bits;
}


// Takes every frame that the link holds, in the order it gives them, and writes the index of each one into indices. It returns the number
// of frames taken. The loop ends at the first empty PeekFrame(), which is the end of a Poll() in the interface.
inline std::size_t Drain(EthernetLink& link, IndexList& indices) {
	std::size_t count = 0U;
	for (;;) {
		std::span<const uint8> frame = link.PeekFrame();
		if (frame.empty()) {
			return count;
		}

		if (count < maximumReceived) {
			indices[count] = IndexOf(frame);
		}

		count++;
		VHAL_CHECK_EQ(link.ReleaseFrame(frame), ResultStatus::ok);
	}
}


// Sends frames 1 to count from the link, one after another, and returns the status of the last send.
inline ResultStatus SendNumbered(EthernetLink& link, uint16 count) {
	ResultStatus status = ResultStatus::ok;
	for (uint16 index = 1U; index <= count; index++) {
		FrameBytes frame = MakeFrame(index);
		status = link.SendFrame(frame);
	}

	return status;
}


// The sending side: frames sent through a FaultLink around linkA arrive at linkB, which has no faults of its own.
struct SendPair {
	SimulatedLink linkA{ macA };
	SimulatedLink linkB{ macB };
	FaultLink faulty{ linkA, 1U };


	SendPair() {
		SimulatedLink::Connect(linkA, linkB);
		linkA.SetUp(true);
		linkB.SetUp(true);
	}
};


// The receiving side: frames that linkB sends arrive at linkA, and the FaultLink around linkA hands them on.
struct ReceivePair {
	SimulatedLink linkA{ macA };
	SimulatedLink linkB{ macB };
	FaultLink faulty{ linkA, 1U };


	ReceivePair() {
		SimulatedLink::Connect(linkA, linkB);
		linkA.SetUp(true);
		linkB.SetUp(true);
	}
};


// A link that refuses one send with busy, the send with the given number counted from 1, and passes every other call to the wrapped link.
class RefusingLink : public EthernetLink {
private:
	EthernetLink& wrapped;
	uint32 refusedCall;
	uint32 sendCalls = 0U;


public:
	RefusingLink(EthernetLink& inner, uint32 refusedSend) : wrapped(inner), refusedCall(refusedSend) {
	}


	MacAddress GetMacAddress() const override {
		return wrapped.GetMacAddress();
	}


	uint16 GetMtu() const override {
		return wrapped.GetMtu();
	}


	bool IsLinkUp() const override {
		return wrapped.IsLinkUp();
	}


	ResultStatus SetLinkStateHandler(LinkStateDelegate handler) override {
		return wrapped.SetLinkStateHandler(handler);
	}


	ResultStatus SendFrame(std::span<const uint8> frame) override {
		sendCalls++;
		if (sendCalls == refusedCall) {
			return ResultStatus::busy;
		}

		return wrapped.SendFrame(frame);
	}


	std::span<const uint8> PeekFrame() override {
		return wrapped.PeekFrame();
	}


	ResultStatus ReleaseFrame(std::span<const uint8> frame) override {
		return wrapped.ReleaseFrame(frame);
	}
};


// A send with the loss rate of 1000 per thousand: every frame vanishes, and each send still returns ok, as a frame lost on the wire does.
static void SendLossDropsEveryFrame() {
	SendPair pair;
	pair.faulty.SetSendRates(FaultRates{ .loss = 1000U });
	VHAL_CHECK_EQ(SendNumbered(pair.faulty, 4U), ResultStatus::ok);

	IndexList received{};
	VHAL_CHECK_EQ(Drain(pair.linkB, received), 0U);
	VHAL_CHECK_EQ(pair.faulty.GetSendCounts().lost, 4U);
}


// A send with the duplicate rate of 1000: each of the frames 1 and 2 arrives twice, one after the other.
static void SendDuplicateSendsEachFrameTwice() {
	SendPair pair;
	pair.faulty.SetSendRates(FaultRates{ .duplicate = 1000U });
	VHAL_CHECK_EQ(SendNumbered(pair.faulty, 2U), ResultStatus::ok);

	IndexList received{};
	VHAL_CHECK_EQ(Drain(pair.linkB, received), 4U);
	VHAL_CHECK_EQ(received[0], 1U);
	VHAL_CHECK_EQ(received[1], 1U);
	VHAL_CHECK_EQ(received[2], 2U);
	VHAL_CHECK_EQ(received[3], 2U);
	VHAL_CHECK_EQ(pair.faulty.GetSendCounts().duplicated, 2U);
}


// A send with the bit-error rate of 1000: the frame differs in exactly one bit, and the bit is behind the 14-byte Ethernet header.
static void SendBitFlipChangesOneBitBehindTheHeader() {
	SendPair pair;
	pair.faulty.SetSendRates(FaultRates{ .bitFlip = 1000U });
	FrameBytes sent = MakeFrame(7U);
	VHAL_CHECK_EQ(pair.faulty.SendFrame(sent), ResultStatus::ok);

	std::span<const uint8> received = pair.linkB.PeekFrame();
	VHAL_CHECK_EQ(received.size(), frameSize);
	VHAL_CHECK_EQ(DifferentBits(sent, received), 1U);
	VHAL_CHECK(std::equal(sent.begin(), sent.begin() + indexOffset, received.begin()));
	VHAL_CHECK_EQ(pair.faulty.GetSendCounts().flipped, 1U);
	VHAL_CHECK_EQ(pair.linkB.ReleaseFrame(received), ResultStatus::ok);
}


// A send with the reorder rate of 1000: frame 1 is held until frame 2 is sent, which holds frame 3 until frame 4 is sent. The order at the
// far end is 2, 1, 4, 3.
static void SendReorderSwapsEachFrameWithTheNext() {
	SendPair pair;
	pair.faulty.SetSendRates(FaultRates{ .reorder = 1000U });
	VHAL_CHECK_EQ(SendNumbered(pair.faulty, 4U), ResultStatus::ok);

	IndexList received{};
	VHAL_CHECK_EQ(Drain(pair.linkB, received), 4U);
	VHAL_CHECK_EQ(received[0], 2U);
	VHAL_CHECK_EQ(received[1], 1U);
	VHAL_CHECK_EQ(received[2], 4U);
	VHAL_CHECK_EQ(received[3], 3U);
	VHAL_CHECK_EQ(pair.faulty.GetSendCounts().reordered, 2U);
}


// A held frame that no next frame follows goes out on the second Poll(), the first one only marks it as waited for.
static void SendHeldFrameGoesOutOnPoll() {
	SendPair pair;
	pair.faulty.SetSendRates(FaultRates{ .reorder = 1000U });
	VHAL_CHECK_EQ(SendNumbered(pair.faulty, 1U), ResultStatus::ok);

	IndexList received{};
	VHAL_CHECK_EQ(Drain(pair.linkB, received), 0U);
	pair.faulty.Poll();
	VHAL_CHECK_EQ(Drain(pair.linkB, received), 0U);
	pair.faulty.Poll();
	VHAL_CHECK_EQ(Drain(pair.linkB, received), 1U);
	VHAL_CHECK_EQ(received[0], 1U);
}


// The link's refusal of a send is returned as it is: a link that is down refuses with notReady and no fault changes that.
static void SendRefusedByTheLinkIsReturned() {
	SendPair pair;
	pair.linkA.SetUp(false);
	FrameBytes frame = MakeFrame(1U);
	VHAL_CHECK_EQ(pair.faulty.SendFrame(frame), ResultStatus::notReady);
}


// A reordered frame over a down link is accepted into the hold, so the call returns ok. It stays held while the link refuses it, and it goes
// out on the first Poll() after the link is up again.
static void ReorderedFrameOverADownLinkStaysHeld() {
	SendPair pair;
	pair.linkA.SetUp(false);
	pair.faulty.SetSendRates(FaultRates{ .reorder = 1000U });
	FrameBytes frame = MakeFrame(1U);
	VHAL_CHECK_EQ(pair.faulty.SendFrame(frame), ResultStatus::ok);
	pair.faulty.Poll();
	pair.faulty.Poll();

	IndexList received{};
	VHAL_CHECK_EQ(Drain(pair.linkB, received), 0U);
	pair.linkA.SetUp(true);
	pair.faulty.Poll();
	VHAL_CHECK_EQ(Drain(pair.linkB, received), 1U);
	VHAL_CHECK_EQ(received[0], 1U);
	VHAL_CHECK_EQ(pair.faulty.GetSendCounts().reordered, 1U);
}


// A duplicate that the wrapped link refuses is not on the wire, so it is not counted. The original frame is still sent and returns ok.
static void RefusedDuplicateIsNotCounted() {
	SimulatedLink linkA{ macA };
	SimulatedLink linkB{ macB };
	SimulatedLink::Connect(linkA, linkB);
	linkA.SetUp(true);
	linkB.SetUp(true);
	RefusingLink refusing(linkA, 2U);
	FaultLink faulty(refusing, 1U);
	faulty.SetSendRates(FaultRates{ .duplicate = 1000U });

	FrameBytes frame = MakeFrame(1U);
	VHAL_CHECK_EQ(faulty.SendFrame(frame), ResultStatus::ok);
	IndexList received{};
	VHAL_CHECK_EQ(Drain(linkB, received), 1U);
	VHAL_CHECK_EQ(received[0], 1U);
	VHAL_CHECK_EQ(faulty.GetSendCounts().duplicated, 0U);
}


// A bit flip on a frame that the wrapped link refuses, then retried, is counted once: the count is of the flip that reached the wire.
static void RefusedBitFlipIsCountedOnceWhenRetried() {
	SimulatedLink linkA{ macA };
	SimulatedLink linkB{ macB };
	SimulatedLink::Connect(linkA, linkB);
	linkA.SetUp(true);
	linkB.SetUp(true);
	RefusingLink refusing(linkA, 1U);
	FaultLink faulty(refusing, 1U);
	faulty.SetSendRates(FaultRates{ .bitFlip = 1000U });

	FrameBytes frame = MakeFrame(5U);
	VHAL_CHECK_EQ(faulty.SendFrame(frame), ResultStatus::busy);
	VHAL_CHECK_EQ(faulty.SendFrame(frame), ResultStatus::ok);
	IndexList received{};
	VHAL_CHECK_EQ(Drain(linkB, received), 1U);
	VHAL_CHECK_EQ(faulty.GetSendCounts().flipped, 1U);
}


// A receive with the loss rate of 1000: every frame that arrives is taken and dropped, and the caller sees nothing.
static void ReceiveLossDropsEveryFrame() {
	ReceivePair pair;
	pair.faulty.SetReceiveRates(FaultRates{ .loss = 1000U });
	VHAL_CHECK_EQ(SendNumbered(pair.linkB, 3U), ResultStatus::ok);

	IndexList received{};
	VHAL_CHECK_EQ(Drain(pair.faulty, received), 0U);
	VHAL_CHECK_EQ(pair.faulty.GetReceiveCounts().lost, 3U);
}


// A receive with the duplicate rate of 1000: each of the frames 1 and 2 is delivered twice, one after the other.
static void ReceiveDuplicateDeliversEachFrameTwice() {
	ReceivePair pair;
	pair.faulty.SetReceiveRates(FaultRates{ .duplicate = 1000U });
	VHAL_CHECK_EQ(SendNumbered(pair.linkB, 2U), ResultStatus::ok);

	IndexList received{};
	VHAL_CHECK_EQ(Drain(pair.faulty, received), 4U);
	VHAL_CHECK_EQ(received[0], 1U);
	VHAL_CHECK_EQ(received[1], 1U);
	VHAL_CHECK_EQ(received[2], 2U);
	VHAL_CHECK_EQ(received[3], 2U);
	VHAL_CHECK_EQ(pair.faulty.GetReceiveCounts().duplicated, 2U);
}


// A receive with the bit-error rate of 1000: the frame the caller gets differs in exactly one bit, behind the Ethernet header.
static void ReceiveBitFlipChangesOneBitBehindTheHeader() {
	ReceivePair pair;
	pair.faulty.SetReceiveRates(FaultRates{ .bitFlip = 1000U });
	FrameBytes sent = MakeFrame(9U);
	VHAL_CHECK_EQ(pair.linkB.SendFrame(sent), ResultStatus::ok);

	std::span<const uint8> received = pair.faulty.PeekFrame();
	VHAL_CHECK_EQ(received.size(), frameSize);
	VHAL_CHECK_EQ(DifferentBits(sent, received), 1U);
	VHAL_CHECK(std::equal(sent.begin(), sent.begin() + indexOffset, received.begin()));
	VHAL_CHECK_EQ(pair.faulty.GetReceiveCounts().flipped, 1U);
	VHAL_CHECK_EQ(pair.faulty.ReleaseFrame(received), ResultStatus::ok);
}


// A receive with the reorder rate of 1000: frame 1 is held until frame 2 arrives, and frame 3 is held until frame 4 arrives. The caller gets
// 2, 1, 4, 3.
static void ReceiveReorderFollowsTheNextFrame() {
	ReceivePair pair;
	pair.faulty.SetReceiveRates(FaultRates{ .reorder = 1000U });
	VHAL_CHECK_EQ(SendNumbered(pair.linkB, 1U), ResultStatus::ok);

	IndexList received{};
	VHAL_CHECK_EQ(Drain(pair.faulty, received), 0U);

	FrameBytes second = MakeFrame(2U);
	FrameBytes third = MakeFrame(3U);
	FrameBytes fourth = MakeFrame(4U);
	VHAL_CHECK_EQ(pair.linkB.SendFrame(second), ResultStatus::ok);
	VHAL_CHECK_EQ(pair.linkB.SendFrame(third), ResultStatus::ok);
	VHAL_CHECK_EQ(pair.linkB.SendFrame(fourth), ResultStatus::ok);

	VHAL_CHECK_EQ(Drain(pair.faulty, received), 4U);
	VHAL_CHECK_EQ(received[0], 2U);
	VHAL_CHECK_EQ(received[1], 1U);
	VHAL_CHECK_EQ(received[2], 4U);
	VHAL_CHECK_EQ(received[3], 3U);
	VHAL_CHECK_EQ(pair.faulty.GetReceiveCounts().reordered, 2U);
}


// A held received frame that no next frame follows comes out on the next PeekFrame(): the first call that finds nothing only marks it.
static void ReceiveHeldFrameComesOutOnTheNextPoll() {
	ReceivePair pair;
	pair.faulty.SetReceiveRates(FaultRates{ .reorder = 1000U });
	VHAL_CHECK_EQ(SendNumbered(pair.linkB, 1U), ResultStatus::ok);

	VHAL_CHECK(pair.faulty.PeekFrame().empty());
	std::span<const uint8> frame = pair.faulty.PeekFrame();
	VHAL_CHECK_EQ(frame.size(), frameSize);
	VHAL_CHECK_EQ(IndexOf(frame), 1U);
	VHAL_CHECK_EQ(pair.faulty.ReleaseFrame(frame), ResultStatus::ok);
}


// With no rates the link passes the frames through in order, and counts no fault.
static void WithoutRatesFramesPassThrough() {
	ReceivePair pair;
	VHAL_CHECK_EQ(SendNumbered(pair.linkB, 3U), ResultStatus::ok);

	IndexList received{};
	VHAL_CHECK_EQ(Drain(pair.faulty, received), 3U);
	VHAL_CHECK_EQ(received[0], 1U);
	VHAL_CHECK_EQ(received[1], 2U);
	VHAL_CHECK_EQ(received[2], 3U);
	VHAL_CHECK_EQ(pair.faulty.GetReceiveCounts().lost, 0U);
	VHAL_CHECK_EQ(pair.faulty.GetSendCounts().lost, 0U);
}


// The counts of one mixed run: 100 frames, each fault at 5 per cent in the receive direction, from a seed.
struct MixedRun {
	IndexList received{};
	std::size_t count = 0U;
	FaultCounts counts{};
};


inline void RunMixed(uint32 seed, MixedRun& run) {
	ReceivePair pair;
	FaultLink mixed(pair.linkA, seed);
	mixed.SetReceiveRates(FaultRates{ .loss = 50U, .duplicate = 50U, .reorder = 50U, .bitFlip = 50U });
	for (uint16 index = 1U; index <= 100U; index++) {
		FrameBytes frame = MakeFrame(index);
		VHAL_CHECK_EQ(pair.linkB.SendFrame(frame), ResultStatus::ok);
		run.count += Drain(mixed, run.received);
	}

	run.count += Drain(mixed, run.received);
	run.count += Drain(mixed, run.received);
	run.counts = mixed.GetReceiveCounts();
}


// The same seed gives the same faults: the frames, their order and the counts are equal. Another seed gives other faults, and every fault
// of the mix fires at least once.
static void SameSeedGivesTheSameFaults() {
	MixedRun first;
	MixedRun second;
	MixedRun other;
	RunMixed(7U, first);
	RunMixed(7U, second);
	RunMixed(8U, other);

	VHAL_CHECK_EQ(first.count, second.count);
	VHAL_CHECK(first.received == second.received);
	VHAL_CHECK_EQ(first.counts.lost, second.counts.lost);
	VHAL_CHECK_EQ(first.counts.duplicated, second.counts.duplicated);
	VHAL_CHECK_EQ(first.counts.reordered, second.counts.reordered);
	VHAL_CHECK_EQ(first.counts.flipped, second.counts.flipped);
	VHAL_CHECK(first.received != other.received || first.counts.lost != other.counts.lost);
	VHAL_CHECK(first.counts.lost > 0U);
	VHAL_CHECK(first.counts.duplicated > 0U);
	VHAL_CHECK(first.counts.reordered > 0U);
	VHAL_CHECK(first.counts.flipped > 0U);
}


} // namespace FaultLinkTest


int main() {
	FaultLinkTest::SendLossDropsEveryFrame();
	FaultLinkTest::SendDuplicateSendsEachFrameTwice();
	FaultLinkTest::SendBitFlipChangesOneBitBehindTheHeader();
	FaultLinkTest::SendReorderSwapsEachFrameWithTheNext();
	FaultLinkTest::SendHeldFrameGoesOutOnPoll();
	FaultLinkTest::SendRefusedByTheLinkIsReturned();
	FaultLinkTest::ReorderedFrameOverADownLinkStaysHeld();
	FaultLinkTest::RefusedDuplicateIsNotCounted();
	FaultLinkTest::RefusedBitFlipIsCountedOnceWhenRetried();
	FaultLinkTest::ReceiveLossDropsEveryFrame();
	FaultLinkTest::ReceiveDuplicateDeliversEachFrameTwice();
	FaultLinkTest::ReceiveBitFlipChangesOneBitBehindTheHeader();
	FaultLinkTest::ReceiveReorderFollowsTheNextFrame();
	FaultLinkTest::ReceiveHeldFrameComesOutOnTheNextPoll();
	FaultLinkTest::WithoutRatesFramesPassThrough();
	FaultLinkTest::SameSeedGivesTheSameFaults();
	return VhalCheck::Finish("TestFaultLink");
}
