#include <VHAL.h>
#include "NcmTestDevices.h"
#include "SimAssert.h"
#include "SimHost.h"
#include <Drivers/Interface/Network/EthernetLink.h>
#include <Drivers/Interface/USB/Class/CDC/NcmFunction.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <span>
#include <type_traits>


// NcmFunction as an Ethernet link: the contract's MAC, MTU and limit, the link state and its handler, the receive view and its
// release, and the send path through EthernetLink&. The frames and the NTB are the hand-written ones of TestNcmData: frame A is a
// 14-byte header, and FrameABlock is the 44-byte NTB-16 block that carries it, sequence 0.
namespace {


static_assert(std::is_base_of_v<EthernetLink, NcmTest::Function>, "NcmFunction implements EthernetLink");


// Frame A: a 14-byte header, broadcast destination, source 02:00:00:00:00:01, type IPv4 (08 00).
constexpr uint8 FrameA[14] = {
	0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
	0x02, 0x00, 0x00, 0x00, 0x00, 0x01,
	0x08, 0x00
};


// Frame A alone in NTB-16, sequence 0: the NTH16 at 0, the frame at 12, the NDP16 at 28 with (12, 14), block length 44 (0x2C).
constexpr uint8 FrameABlock[44] = {
	0x4E, 0x43, 0x4D, 0x48, 0x0C, 0x00, 0x00, 0x00, 0x2C, 0x00, 0x1C, 0x00,
	0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x02, 0x00, 0x00, 0x00, 0x00, 0x01, 0x08, 0x00,
	0x00, 0x00,
	0x4E, 0x43, 0x4D, 0x30, 0x10, 0x00, 0x00, 0x00, 0x0C, 0x00, 0x0E, 0x00, 0x00, 0x00, 0x00, 0x00
};


static_assert(sizeof(FrameABlock) == 44, "the single-frame block is 44 bytes");


struct StateEvents {
	uint32 changes = 0;
	bool last = false;
};


void RecordState(void* context, bool up) {
	StateEvents* events = static_cast<StateEvents*>(context);
	events->changes++;
	events->last = up;
}


EthernetLink::LinkStateDelegate StateHandler(StateEvents& events) {
	return EthernetLink::LinkStateDelegate::FromRaw(&RecordState, &events);
}


// The host sends one block on the bulk OUT endpoint, then the device parses it.
void HostSendBlock(NcmFixture& fixture) {
	SIM_EXPECT(fixture.sim.HasArmedTransfer(0x02));
	SIM_EXPECT(fixture.sim.HostOut(0x02, FrameABlock).IsOk());
	fixture.device.Process();
}


// The MAC and the MTU, and the MAC setter's refusal once the function is configured.
void TestContractMembers() {
	NcmFixture fixture;
	SIM_EXPECT(fixture.function.GetMacAddress().IsZero());
	SIM_EXPECT_EQ(fixture.function.GetMtu(), EthernetLink::DefaultMtu);
	SIM_EXPECT(!fixture.function.IsLinkUp());

	const MacAddress deviceMac{ { 0x02, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE } };
	SIM_EXPECT_EQ(fixture.function.SetMacAddress(deviceMac), ResultStatus::ok);
	SIM_EXPECT(fixture.function.GetMacAddress() == deviceMac);

	fixture.Configure();
	SIM_EXPECT_EQ(fixture.function.SetMacAddress(deviceMac), ResultStatus::busy);
	StateEvents events;
	SIM_EXPECT_EQ(fixture.function.SetLinkStateHandler(StateHandler(events)), ResultStatus::busy);
}


// The link is down until the host opens the data path, follows the application's state while it is open, and is down again when
// the path closes. Every change reaches the handler once, and only changes do.
void TestLinkStateAndHandler() {
	NcmFixture fixture;
	StateEvents events;
	SIM_EXPECT_EQ(fixture.function.SetLinkStateHandler(StateHandler(events)), ResultStatus::ok);
	SIM_EXPECT(!fixture.function.IsLinkUp());

	fixture.Configure();
	SIM_EXPECT(!fixture.function.IsLinkUp());
	SIM_EXPECT_EQ(fixture.SelectAlternate(1), ResultStatus::ok);
	SIM_EXPECT(fixture.function.IsLinkUp());
	SIM_EXPECT_EQ(events.changes, 1);
	SIM_EXPECT(events.last);

	fixture.function.SetLinkUp(false);
	SIM_EXPECT(!fixture.function.IsLinkUp());
	SIM_EXPECT_EQ(events.changes, 2);
	SIM_EXPECT(!events.last);

	fixture.function.SetLinkUp(false);
	SIM_EXPECT_EQ(events.changes, 2);

	fixture.function.SetLinkUp(true);
	SIM_EXPECT(fixture.function.IsLinkUp());
	SIM_EXPECT_EQ(events.changes, 3);
	SIM_EXPECT(events.last);

	SIM_EXPECT_EQ(fixture.SelectAlternate(0), ResultStatus::ok);
	SIM_EXPECT(!fixture.function.IsLinkUp());
	SIM_EXPECT_EQ(events.changes, 4);
	SIM_EXPECT(!events.last);
}


// The received frame is the receive queue's slot, not a copy: PeekFrame returns the same view until ReleaseFrame takes it back.
void TestReceiveView() {
	NcmFixture fixture;
	fixture.Configure();
	SIM_EXPECT_EQ(fixture.SelectAlternate(1), ResultStatus::ok);
	HostSendBlock(fixture);

	std::span<const uint8> frame = fixture.function.PeekFrame();
	SIM_EXPECT_EQ(frame.size(), sizeof(FrameA));
	SIM_EXPECT(std::equal(frame.begin(), frame.end(), FrameA));
	std::span<const uint8> again = fixture.function.PeekFrame();
	SIM_EXPECT(frame.data() == again.data());

	// Another buffer with the same bytes is not the outstanding view.
	std::array<uint8, sizeof(FrameA)> copy = {};
	std::copy(std::begin(FrameA), std::end(FrameA), copy.begin());
	SIM_EXPECT_EQ(fixture.function.ReleaseFrame(copy), ResultStatus::invalidParameter);
	SIM_EXPECT_EQ(fixture.function.PeekFrame().size(), sizeof(FrameA));

	SIM_EXPECT_EQ(fixture.function.ReleaseFrame(frame), ResultStatus::ok);
	SIM_EXPECT(fixture.function.PeekFrame().empty());
	SIM_EXPECT_EQ(fixture.function.ReleaseFrame(frame), ResultStatus::notFound);
	SIM_EXPECT_EQ(fixture.function.NextFrameLength(), 0);
}


// A session end clears the receive queue, so an outstanding view is gone and the old view reports notFound.
void TestReceiveViewAfterSessionEnd() {
	NcmFixture fixture;
	fixture.Configure();
	SIM_EXPECT_EQ(fixture.SelectAlternate(1), ResultStatus::ok);
	HostSendBlock(fixture);
	std::span<const uint8> frame = fixture.function.PeekFrame();
	SIM_EXPECT_EQ(frame.size(), sizeof(FrameA));

	SIM_EXPECT_EQ(fixture.SelectAlternate(0), ResultStatus::ok);
	SIM_EXPECT(fixture.function.PeekFrame().empty());
	SIM_EXPECT_EQ(fixture.function.ReleaseFrame(frame), ResultStatus::notFound);
}


// The send path through the interface: notReady before the path opens and while the application's link is down, ok when frames can flow.
void TestSendThroughTheContract() {
	NcmFixture fixture;
	fixture.Configure();
	EthernetLink& link = fixture.function;
	SIM_EXPECT_EQ(link.SendFrame(FrameA), ResultStatus::notReady);

	SIM_EXPECT_EQ(fixture.SelectAlternate(1), ResultStatus::ok);
	SIM_EXPECT_EQ(link.SendFrame(FrameA), ResultStatus::ok);
	fixture.device.Process();
	SIM_EXPECT_EQ(fixture.function.GetCounters().framesSent, 1);

	fixture.function.SetLinkUp(false);
	SIM_EXPECT_EQ(link.SendFrame(FrameA), ResultStatus::notReady);
	fixture.function.SetLinkUp(true);
	SIM_EXPECT_EQ(link.SendFrame(FrameA), ResultStatus::ok);
	SIM_EXPECT_EQ(fixture.device.GetErrorCount(), 0);
}


// The contract's calls are thread context: from an interrupt the frame calls refuse and change nothing.
void TestInterruptContextRefuses() {
	NcmFixture fixture;
	fixture.Configure();
	SIM_EXPECT_EQ(fixture.SelectAlternate(1), ResultStatus::ok);

	simInterruptContext = true;
	SIM_EXPECT(fixture.function.PeekFrame().empty());
	SIM_EXPECT_EQ(fixture.function.ReleaseFrame(FrameA), ResultStatus::busy);
	SIM_EXPECT_EQ(fixture.function.SendFrame(FrameA), ResultStatus::busy);
	simInterruptContext = false;

	SIM_EXPECT_EQ(fixture.function.SendFrame(FrameA), ResultStatus::ok);
	SIM_EXPECT_EQ(fixture.function.NextFrameLength(), 0);
}


}


int main() {
	TestContractMembers();
	TestLinkStateAndHandler();
	TestReceiveView();
	TestReceiveViewAfterSessionEnd();
	TestSendThroughTheContract();
	TestInterruptContextRefuses();
	return SimTest::Finish("TestNcmContract");
}
