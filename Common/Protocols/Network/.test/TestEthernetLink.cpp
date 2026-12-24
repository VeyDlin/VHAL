#include "LoopbackLink.h"
#include <TestRunner.h>
#include <Protocols/Network/EthernetLink.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <span>
#include <type_traits>


// The Ethernet link contract, checked on the loopback link with frames written by hand. The tests cover what a link promises: a
// frame shorter than the header or longer than the MTU is refused, a sent frame is copied, a received frame is a view into the
// link's storage and is given back with ReleaseFrame(), one frame is outstanding at a time, and the state handler runs when the
// state changes and not otherwise.
namespace {


static_assert(std::is_abstract_v<EthernetLink>, "EthernetLink is an interface");
static_assert(EthernetLink::DefaultMtu == 1500, "the default Ethernet MTU is 1500 bytes of payload");
static_assert(EthernetLink::FrameHeaderSize == 14, "an Ethernet II header is 14 bytes");
static_assert(EthernetLink::MaxFrameSize == 1514, "the default frame limit is 1514 bytes without the FCS");


// A 14-byte header: broadcast destination, source 02:00:00:00:00:01, type IPv4.
constexpr std::array<uint8, 14> FrameA = {
	0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
	0x02, 0x00, 0x00, 0x00, 0x00, 0x01,
	0x08, 0x00
};


// A 20-byte frame: a header and six payload bytes.
constexpr std::array<uint8, 20> FrameB = {
	0x02, 0x00, 0x00, 0x00, 0x00, 0x02,
	0x02, 0x00, 0x00, 0x00, 0x00, 0x01,
	0x08, 0x00,
	0x10, 0x11, 0x12, 0x13, 0x14, 0x15
};


struct StateEvents {
	uint32 changes = 0;
	bool last = false;
};


void RecordState(void* context, bool up) {
	StateEvents* events = static_cast<StateEvents*>(context);
	events->changes++;
	events->last = up;
}


// The state handler is a Delegate bound to a plain function and a context object, the way a link reports.
EthernetLink::LinkStateDelegate StateHandler(StateEvents& events) {
	return EthernetLink::LinkStateDelegate::FromRaw(&RecordState, &events);
}


TEST_CASE(TestMetadata) {
	LoopbackLink link;
	VHAL_CHECK(link.GetMacAddress().IsZero());
	VHAL_CHECK_EQ(link.GetMtu(), EthernetLink::DefaultMtu);
	VHAL_CHECK(!link.IsLinkUp());

	const MacAddress mac{ { 0x02, 0x11, 0x22, 0x33, 0x44, 0x55 } };
	link.mac = mac;
	VHAL_CHECK(link.GetMacAddress() == mac);

	link.mtu = 1400;
	VHAL_CHECK_EQ(link.GetMtu(), 1400);
}


TEST_CASE(TestSendRequiresUp) {
	LoopbackLink link;
	VHAL_CHECK_EQ(link.SendFrame(FrameA), ResultStatus::notReady);

	StateEvents events;
	VHAL_CHECK_EQ(link.SetLinkStateHandler(StateHandler(events)), ResultStatus::ok);
	link.SetUp(true);
	VHAL_CHECK_EQ(events.changes, 1);
	VHAL_CHECK(events.last);
	VHAL_CHECK_EQ(link.SendFrame(FrameA), ResultStatus::ok);
}


// SendFrame copies: the caller's buffer can be changed at once, and the received frame keeps the sent bytes.
TEST_CASE(TestSentFrameIsCopied) {
	LoopbackLink link;
	link.SetUp(true);
	std::array<uint8, 20> frame = FrameB;
	VHAL_CHECK_EQ(link.SendFrame(frame), ResultStatus::ok);
	std::fill(frame.begin(), frame.end(), 0xEE);

	std::span<const uint8> received = link.PeekFrame();
	VHAL_CHECK_EQ(received.size(), FrameB.size());
	VHAL_CHECK(std::equal(received.begin(), received.end(), FrameB.begin()));
}


// PeekFrame lends the link's storage, not a copy, and the same frame comes back until it is released.
TEST_CASE(TestReceivedFrameIsAView) {
	LoopbackLink link;
	link.SetUp(true);
	VHAL_CHECK_EQ(link.SendFrame(FrameB), ResultStatus::ok);

	std::span<const uint8> first = link.PeekFrame();
	std::span<const uint8> second = link.PeekFrame();
	VHAL_CHECK_EQ(first.size(), FrameB.size());
	VHAL_CHECK(first.data() == link.Storage().data());
	VHAL_CHECK(first.data() == second.data());
	VHAL_CHECK_EQ(first.size(), second.size());
}


TEST_CASE(TestReleaseRefusals) {
	LoopbackLink link;
	link.SetUp(true);
	VHAL_CHECK_EQ(link.SendFrame(FrameB), ResultStatus::ok);
	std::span<const uint8> received = link.PeekFrame();

	// The same bytes from another buffer are not the lent view.
	std::array<uint8, 20> copy = FrameB;
	VHAL_CHECK_EQ(link.ReleaseFrame(copy), ResultStatus::invalidParameter);

	// A part of the view is not the view either.
	VHAL_CHECK_EQ(link.ReleaseFrame(received.first(10)), ResultStatus::invalidParameter);

	// A refused release keeps the frame.
	VHAL_CHECK_EQ(link.PeekFrame().size(), FrameB.size());
	VHAL_CHECK_EQ(link.ReleaseFrame(received), ResultStatus::ok);
	VHAL_CHECK(link.PeekFrame().empty());

	// Nothing is outstanding now.
	VHAL_CHECK_EQ(link.ReleaseFrame(received), ResultStatus::notFound);
	VHAL_CHECK_EQ(link.ReleaseFrame({}), ResultStatus::notFound);
}


TEST_CASE(TestOneFrameOutstanding) {
	LoopbackLink link;
	link.SetUp(true);
	VHAL_CHECK_EQ(link.SendFrame(FrameA), ResultStatus::ok);
	VHAL_CHECK_EQ(link.SendFrame(FrameB), ResultStatus::busy);

	std::span<const uint8> received = link.PeekFrame();
	VHAL_CHECK_EQ(link.ReleaseFrame(received), ResultStatus::ok);
	VHAL_CHECK_EQ(link.SendFrame(FrameB), ResultStatus::ok);
	VHAL_CHECK_EQ(link.PeekFrame().size(), FrameB.size());
}


// A frame of exactly the header or of exactly the MTU plus the header passes; one byte outside is refused.
TEST_CASE(TestFrameSizeBounds) {
	LoopbackLink link;
	link.SetUp(true);
	std::array<uint8, EthernetLink::MaxFrameSize + 1> bytes{};

	VHAL_CHECK_EQ(link.SendFrame(std::span<const uint8>(bytes).first(EthernetLink::FrameHeaderSize - 1)), ResultStatus::invalidParameter);
	VHAL_CHECK_EQ(link.SendFrame(std::span<const uint8>(bytes).first(EthernetLink::FrameHeaderSize)), ResultStatus::ok);
	VHAL_CHECK_EQ(link.ReleaseFrame(link.PeekFrame()), ResultStatus::ok);
	VHAL_CHECK_EQ(link.SendFrame(std::span<const uint8>(bytes).first(EthernetLink::MaxFrameSize)), ResultStatus::ok);
	VHAL_CHECK_EQ(link.ReleaseFrame(link.PeekFrame()), ResultStatus::ok);
	VHAL_CHECK_EQ(link.SendFrame(std::span<const uint8>(bytes)), ResultStatus::invalidParameter);

	// A link with a smaller MTU takes frames up to its own limit.
	link.mtu = 1400;
	VHAL_CHECK_EQ(link.SendFrame(std::span<const uint8>(bytes).first(1400 + EthernetLink::FrameHeaderSize)), ResultStatus::ok);
	VHAL_CHECK_EQ(link.ReleaseFrame(link.PeekFrame()), ResultStatus::ok);
	VHAL_CHECK_EQ(link.SendFrame(std::span<const uint8>(bytes).first(1400 + EthernetLink::FrameHeaderSize + 1)), ResultStatus::invalidParameter);
}


TEST_CASE(TestLinkStateNotifications) {
	LoopbackLink link;
	StateEvents events;
	VHAL_CHECK_EQ(link.SetLinkStateHandler(StateHandler(events)), ResultStatus::ok);

	link.SetUp(true);
	VHAL_CHECK_EQ(events.changes, 1);
	VHAL_CHECK(events.last);

	// The same state again is not a change.
	link.SetUp(true);
	VHAL_CHECK_EQ(events.changes, 1);

	link.SetUp(false);
	VHAL_CHECK_EQ(events.changes, 2);
	VHAL_CHECK(!events.last);

	// A cleared handler hears nothing.
	VHAL_CHECK_EQ(link.SetLinkStateHandler(EthernetLink::LinkStateDelegate()), ResultStatus::ok);
	link.SetUp(true);
	VHAL_CHECK_EQ(events.changes, 2);

	// A new handler hears the next change.
	VHAL_CHECK_EQ(link.SetLinkStateHandler(StateHandler(events)), ResultStatus::ok);
	link.SetUp(false);
	VHAL_CHECK_EQ(events.changes, 3);
	VHAL_CHECK(!events.last);
}


// A link that goes down may discard the outstanding view: the frame is gone, and releasing the old view reports it.
TEST_CASE(TestDownDiscardsOutstandingFrame) {
	LoopbackLink link;
	link.SetUp(true);
	VHAL_CHECK_EQ(link.SendFrame(FrameB), ResultStatus::ok);
	std::span<const uint8> received = link.PeekFrame();

	link.SetUp(false);
	VHAL_CHECK(link.PeekFrame().empty());
	VHAL_CHECK_EQ(link.ReleaseFrame(received), ResultStatus::notFound);

	link.SetUp(true);
	VHAL_CHECK_EQ(link.SendFrame(FrameA), ResultStatus::ok);
	VHAL_CHECK_EQ(link.ReleaseFrame(link.PeekFrame()), ResultStatus::ok);
}


void IgnoreService(void*) {
}


// A link without a service handler of its own answers notSupported, for an installed handler and for an empty one: the base class decides.
TEST_CASE(TestLinkWithoutServiceAnswersNotSupported) {
	static_assert(std::is_same_v<EthernetLink::ServiceDelegate, Callback::Delegate<void()>>, "the service handler is a void() delegate");
	LoopbackLink link;
	VHAL_CHECK_EQ(link.SetServiceHandler(EthernetLink::ServiceDelegate::FromRaw(&IgnoreService, nullptr)), ResultStatus::notSupported);
	VHAL_CHECK_EQ(link.SetServiceHandler(EthernetLink::ServiceDelegate{}), ResultStatus::notSupported);
}


}


int main() {
	TestRunner::RunAll();
	return VhalCheck::Finish("TestEthernetLink");
}
