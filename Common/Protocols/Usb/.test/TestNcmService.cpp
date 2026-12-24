#include <VHAL.h>
#include "NcmTestDevices.h"
#include "SimAssert.h"
#include "SimHost.h"
#include <Protocols/Usb/Class/Cdc/NcmNtb16.h>
#include <array>
#include <cstddef>
#include <span>


// The service handler of the function (EthernetLink::SetServiceHandler). Each event of the list in the class comment calls it, and the
// events are checked one at a time. A thread that calls Process() only when the handler has run sees every frame, both ways, and the
// same frames as a thread that calls Process() all the time, over a random run with resets, halts, alternate settings, a lost link and
// full queues. The expected bytes are written here; the function is not the reference.
namespace {


// Frame A: a 14-byte header only, to ff:ff:ff:ff:ff:ff from 02:00:00:00:00:01, type IPv4 (08 00).
constexpr uint8 FrameA[14] = {
	0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
	0x02, 0x00, 0x00, 0x00, 0x00, 0x01,
	0x08, 0x00
};


// Frame B: 20 bytes, a header and six payload bytes 10 to 15.
constexpr uint8 FrameB[20] = {
	0x02, 0x00, 0x00, 0x00, 0x00, 0x02,
	0x02, 0x00, 0x00, 0x00, 0x00, 0x01,
	0x08, 0x00,
	0x10, 0x11, 0x12, 0x13, 0x14, 0x15
};


// Frame A alone, sequence 0: block length 44 (0x2C), NDP at 28 (0x1C) with (12, 14). The same bytes as the data tests use.
constexpr uint8 FrameABlock[44] = {
	0x4E, 0x43, 0x4D, 0x48, 0x0C, 0x00, 0x00, 0x00, 0x2C, 0x00, 0x1C, 0x00,
	0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x02, 0x00, 0x00, 0x00, 0x00, 0x01, 0x08, 0x00,
	0x00, 0x00,
	0x4E, 0x43, 0x4D, 0x30, 0x10, 0x00, 0x00, 0x00, 0x0C, 0x00, 0x0E, 0x00, 0x00, 0x00, 0x00, 0x00
};


static_assert(sizeof(FrameABlock) == 44, "the single-frame block is 44 bytes");


// The endpoints of NcmTest::ExplicitUsb: notification IN 0x83, bulk IN 0x81, bulk OUT 0x02.
constexpr uint8 NotifyIn = 0x83;
constexpr uint8 BulkIn = 0x81;
constexpr uint8 BulkOut = 0x02;


// The handler's calls. The handler runs in the call that caused the event, so a test takes the count before the call and checks it after.
struct ServiceCounter {
	uint32 calls = 0;
};


void CountService(void* context) {
	static_cast<ServiceCounter*>(context)->calls++;
}


NcmTest::Function::ServiceDelegate CounterDelegate(ServiceCounter& counter) {
	return NcmTest::Function::ServiceDelegate::FromRaw(&CountService, &counter);
}


// Installs the handler before the function is configured, as the rule asks, then configures and opens the data path.
void OpenSessionWithService(NcmFixture& fixture, ServiceCounter& counter) {
	SIM_EXPECT_EQ(fixture.function.SetServiceHandler(CounterDelegate(counter)), ResultStatus::ok);
	fixture.Configure();
	SIM_EXPECT_EQ(fixture.SelectAlternate(1), ResultStatus::ok);
}


// The host sends one block on the bulk OUT endpoint, then the device parses it at once.
template<std::size_t Size>
void HostSendBlock(NcmFixture& fixture, const uint8 (&block)[Size]) {
	SIM_EXPECT(fixture.sim.HasArmedTransfer(BulkOut));
	SIM_EXPECT(fixture.sim.HostOut(BulkOut, block).IsOk());
	fixture.device.Process();
}


// Test 1: a complete OUT block calls the handler, inside the host's transfer that completes it.
void TestCompleteOutBlockCallsService() {
	NcmFixture fixture;
	ServiceCounter counter;
	OpenSessionWithService(fixture, counter);

	uint32 before = counter.calls;
	SIM_EXPECT(fixture.sim.HasArmedTransfer(BulkOut));
	SIM_EXPECT(fixture.sim.HostOut(BulkOut, FrameABlock).IsOk());
	SIM_EXPECT(counter.calls > before);
	SIM_EXPECT_EQ(fixture.device.GetErrorCount(), 0);
}


// Test 2: a zero-length packet on the OUT endpoint calls the handler, because the endpoint is armed again by Process().
void TestOutZeroLengthPacketCallsService() {
	NcmFixture fixture;
	ServiceCounter counter;
	OpenSessionWithService(fixture, counter);

	uint32 before = counter.calls;
	SIM_EXPECT(fixture.sim.HasArmedTransfer(BulkOut));
	SIM_EXPECT(fixture.sim.HostOut(BulkOut, std::span<const uint8>()).IsOk());
	SIM_EXPECT(counter.calls > before);
}


// Test 3: the host halts the OUT endpoint and clears it: the clear calls the handler.
void TestOutHaltClearCallsService() {
	NcmFixture fixture;
	ServiceCounter counter;
	OpenSessionWithService(fixture, counter);

	SIM_EXPECT_EQ(SimHost::Control(fixture.sim, SimHost::MakeSetup(0x02, 3, 0x0000, BulkOut, 0)), ResultStatus::ok);
	uint32 before = counter.calls;
	SIM_EXPECT_EQ(SimHost::Control(fixture.sim, SimHost::MakeSetup(0x02, 1, 0x0000, BulkOut, 0)), ResultStatus::ok);
	SIM_EXPECT(counter.calls > before);
}


// Test 4: an IN transfer ends while a frame waits behind the block in flight. The second frame is queued after the first block is taken
// by the endpoint, so only the end of the transfer lets the next Process() send it. The end calls the handler.
void TestInTransferEndCallsService() {
	NcmFixture fixture;
	ServiceCounter counter;
	OpenSessionWithService(fixture, counter);

	SIM_EXPECT_EQ(fixture.function.SendFrame(FrameA), ResultStatus::ok);
	fixture.device.Process();
	SIM_EXPECT(fixture.sim.HasArmedTransfer(BulkIn));
	SIM_EXPECT_EQ(fixture.function.SendFrame(FrameB), ResultStatus::ok);

	std::array<uint8, 2048> in{};
	uint32 received = 0;
	uint32 before = counter.calls;
	SIM_EXPECT_EQ(fixture.sim.HostIn(BulkIn, in, received), ResultStatus::ok);
	SIM_EXPECT(counter.calls > before);
}


// Test 5: the host halts the IN endpoint and clears it: the clear calls the handler.
void TestInHaltClearCallsService() {
	NcmFixture fixture;
	ServiceCounter counter;
	OpenSessionWithService(fixture, counter);

	SIM_EXPECT_EQ(SimHost::Control(fixture.sim, SimHost::MakeSetup(0x02, 3, 0x0000, BulkIn, 0)), ResultStatus::ok);
	uint32 before = counter.calls;
	SIM_EXPECT_EQ(SimHost::Control(fixture.sim, SimHost::MakeSetup(0x02, 1, 0x0000, BulkIn, 0)), ResultStatus::ok);
	SIM_EXPECT(counter.calls > before);
}


// Test 6: the speed change of alternate 1 is read by the host, and the end of the notification calls the handler.
void TestNotificationEndCallsService() {
	NcmFixture fixture;
	ServiceCounter counter;
	OpenSessionWithService(fixture, counter);

	SIM_EXPECT(fixture.sim.HasArmedTransfer(NotifyIn));
	std::array<uint8, 64> notification{};
	uint32 received = 0;
	uint32 before = counter.calls;
	SIM_EXPECT_EQ(fixture.sim.HostIn(NotifyIn, notification, received), ResultStatus::ok);
	SIM_EXPECT(counter.calls > before);
}


// Test 7: the host halts the notification endpoint and clears it while the speed change waits: the clear calls the handler.
void TestNotificationHaltClearCallsService() {
	NcmFixture fixture;
	ServiceCounter counter;
	OpenSessionWithService(fixture, counter);

	SIM_EXPECT_EQ(SimHost::Control(fixture.sim, SimHost::MakeSetup(0x02, 3, 0x0000, NotifyIn, 0)), ResultStatus::ok);
	uint32 before = counter.calls;
	SIM_EXPECT_EQ(SimHost::Control(fixture.sim, SimHost::MakeSetup(0x02, 1, 0x0000, NotifyIn, 0)), ResultStatus::ok);
	SIM_EXPECT(counter.calls > before);
}


// Test 8: alternate 1 opens the data path, and the handler runs in that call.
void TestAlternateOneCallsService() {
	NcmFixture fixture;
	ServiceCounter counter;
	SIM_EXPECT_EQ(fixture.function.SetServiceHandler(CounterDelegate(counter)), ResultStatus::ok);
	fixture.Configure();

	uint32 before = counter.calls;
	SIM_EXPECT_EQ(fixture.SelectAlternate(1), ResultStatus::ok);
	SIM_EXPECT(counter.calls > before);
}


// Test 9: alternate 0 closes the data path, and the handler runs in that call.
void TestAlternateZeroCallsService() {
	NcmFixture fixture;
	ServiceCounter counter;
	OpenSessionWithService(fixture, counter);

	uint32 before = counter.calls;
	SIM_EXPECT_EQ(fixture.SelectAlternate(0), ResultStatus::ok);
	SIM_EXPECT(counter.calls > before);
}


// Test 10: a bus reset ends the session, and the handler runs in the reset.
void TestBusResetCallsService() {
	NcmFixture fixture;
	ServiceCounter counter;
	OpenSessionWithService(fixture, counter);

	uint32 before = counter.calls;
	fixture.sim.InjectBusReset();
	SIM_EXPECT(counter.calls > before);
}


// Test 11: SET_CONFIGURATION(0) ends the session, and the handler runs in that call.
void TestDeconfigureCallsService() {
	NcmFixture fixture;
	ServiceCounter counter;
	OpenSessionWithService(fixture, counter);

	uint32 before = counter.calls;
	SIM_EXPECT_EQ(fixture.Deconfigure(), ResultStatus::ok);
	SIM_EXPECT(counter.calls > before);
}


// Test 12: the application reports the link down while the host holds it up. The change is sent by Process(), so the handler runs
// in SetLinkUp(). The host takes both notifications first, so that it holds the link up.
void TestLinkChangeCallsService() {
	NcmFixture fixture;
	ServiceCounter counter;
	OpenSessionWithService(fixture, counter);

	std::array<uint8, 64> notification{};
	uint32 received = 0;
	SIM_EXPECT_EQ(fixture.sim.HostIn(NotifyIn, notification, received), ResultStatus::ok);
	SIM_EXPECT(fixture.sim.HasArmedTransfer(NotifyIn));
	SIM_EXPECT_EQ(fixture.sim.HostIn(NotifyIn, notification, received), ResultStatus::ok);
	fixture.device.Process();

	uint32 before = counter.calls;
	fixture.function.SetLinkUp(false);
	SIM_EXPECT(counter.calls > before);

	// The link comes back before a pass has told the host that it was down. The host has nothing to hear, and the thread still has: frames
	// that waited for the link can go out.
	before = counter.calls;
	fixture.function.SetLinkUp(true);
	SIM_EXPECT(fixture.function.IsLinkUp());
	SIM_EXPECT(counter.calls > before);
}


// Test 13: a frame that SendFrame() queues calls the handler inside that call. A refused frame, with the data path closed, does not.
void TestQueuedFrameCallsService() {
	NcmFixture fixture;
	ServiceCounter counter;
	OpenSessionWithService(fixture, counter);

	uint32 before = counter.calls;
	SIM_EXPECT_EQ(fixture.function.SendFrame(FrameA), ResultStatus::ok);
	SIM_EXPECT(counter.calls > before);

	SIM_EXPECT_EQ(fixture.SelectAlternate(0), ResultStatus::ok);
	before = counter.calls;
	SIM_EXPECT_EQ(fixture.function.SendFrame(FrameB), ResultStatus::notReady);
	SIM_EXPECT_EQ(counter.calls, before);
}


// Test 14: without a handler the function works as before: a block is received, a frame is sent and the host takes it.
void TestNoHandlerRunsSession() {
	NcmFixture fixture;
	fixture.Configure();
	SIM_EXPECT_EQ(fixture.SelectAlternate(1), ResultStatus::ok);

	HostSendBlock(fixture, FrameABlock);
	SIM_EXPECT_EQ(fixture.function.NextFrameLength(), 14);
	SIM_EXPECT_EQ(fixture.function.SendFrame(FrameB), ResultStatus::ok);
	fixture.device.Process();
	SIM_EXPECT(fixture.sim.HasArmedTransfer(BulkIn));
	std::array<uint8, 2048> in{};
	uint32 received = 0;
	SIM_EXPECT_EQ(fixture.sim.HostIn(BulkIn, in, received), ResultStatus::ok);
	SIM_EXPECT_EQ(received, 48);
	SIM_EXPECT_EQ(fixture.device.GetErrorCount(), 0);
}


// Test 15: a handler taken away before the function is configured is not called by any event.
void TestRemovedHandlerIsNotCalled() {
	NcmFixture fixture;
	ServiceCounter counter;
	SIM_EXPECT_EQ(fixture.function.SetServiceHandler(CounterDelegate(counter)), ResultStatus::ok);
	SIM_EXPECT_EQ(fixture.function.SetServiceHandler(NcmTest::Function::ServiceDelegate{}), ResultStatus::ok);
	fixture.Configure();
	SIM_EXPECT_EQ(fixture.SelectAlternate(1), ResultStatus::ok);
	HostSendBlock(fixture, FrameABlock);
	SIM_EXPECT_EQ(fixture.function.SendFrame(FrameB), ResultStatus::ok);
	SIM_EXPECT_EQ(counter.calls, 0);
}


// Test 16: once the function is configured, the handler cannot be installed or removed (busy), and the one installed stays.
void TestHandlerRefusedOnceConfigured() {
	NcmFixture fixture;
	ServiceCounter counter;
	ServiceCounter other;
	OpenSessionWithService(fixture, counter);

	SIM_EXPECT_EQ(fixture.function.SetServiceHandler(CounterDelegate(other)), ResultStatus::busy);
	SIM_EXPECT_EQ(fixture.function.SetServiceHandler(NcmTest::Function::ServiceDelegate{}), ResultStatus::busy);
	uint32 before = counter.calls;
	HostSendBlock(fixture, FrameABlock);
	SIM_EXPECT(counter.calls > before);
	SIM_EXPECT_EQ(other.calls, 0);
}


// The random run. A thread model: the handler sets a signal, and the thread passes when the signal is new. Policy::Always passes at each
// step; Policy::OnService passes only when the handler has run since its last pass.
enum class Policy : uint8 {
	Always,
	OnService
};


// The observable outcome of a run: the frames the host read, in order, the frames the thread took, the accepted sends, and the counters.
// The events count what the run did, so that a test can show that the run reached each kind.
struct Outcome {
	uint64 hostHash = 0;
	uint32 hostFrames = 0;
	uint64 appHash = 0;
	uint32 appFrames = 0;
	uint32 accepted = 0;
	NcmTest::Function::Counters counters{};
	uint32 resets = 0;
	uint32 deconfigurations = 0;
	uint32 alternateSettings = 0;
	uint32 linkChanges = 0;
	uint32 halts = 0;
	uint32 queueFull = 0;
	uint32 linkDown = 0;
};


// A small generator, so that a seed gives the same run for each policy.
struct Random {
	uint32 state = 1;

	// A splitmix-style step: the low bits of the outputs are mixed too, so the choices taken by modulo are not bound to the sequence.
	uint32 Next() {
		state += 0x9E3779B9U;
		uint32 mixed = state;
		mixed = (mixed ^ (mixed >> 16)) * 0x85EBCA6BU;
		mixed = (mixed ^ (mixed >> 13)) * 0xC2B2AE35U;
		return mixed ^ (mixed >> 16);
	}
};


// The state of one run: the fixture, the handler's count, what the thread has seen of it, and the outcome.
struct Run {
	NcmFixture& fixture;
	ServiceCounter& counter;
	Policy policy;
	Outcome& outcome;
	Random& random;
	uint32 seen = 0;
	uint16 hostSequence = 0;
	bool configured = true;
};


// FNV-1a over the bytes of a frame and its length, so that the order and the content of the frames decide the hash.
void Mix(uint64& hash, std::span<const uint8> bytes) {
	for (uint8 byte : bytes) {
		hash ^= byte;
		hash *= 1099511628211ULL;
	}

	hash ^= bytes.size();
	hash *= 1099511628211ULL;
}


// The thread takes every frame that waits, after Process().
void Drain(Run& run) {
	for (;;) {
		std::span<const uint8> frame = run.fixture.function.PeekFrame();
		if (frame.empty()) {
			return;
		}

		Mix(run.outcome.appHash, frame);
		run.outcome.appFrames++;
		SIM_EXPECT_EQ(run.fixture.function.ReleaseFrame(frame), ResultStatus::ok);
	}
}


// True when the thread wakes: at each step under Always, and after a new handler call under OnService.
bool ThreadWakes(const Run& run) {
	return run.policy == Policy::Always || run.counter.calls != run.seen;
}


// One pass of the thread. The signal is taken before Process(), so a call made meanwhile is seen by the next pass.
void Pass(Run& run) {
	run.seen = run.counter.calls;
	run.fixture.device.Process();
	Drain(run);
}


// The host reads the bulk IN endpoint when it has a block, and checks the block's frames into the outcome.
void HostReadIn(Run& run) {
	if (!run.fixture.sim.HasArmedTransfer(BulkIn) || run.fixture.sim.IsStalled(BulkIn)) {
		return;
	}

	std::array<uint8, 2048> block{};
	uint32 received = 0;
	SIM_EXPECT_EQ(run.fixture.sim.HostIn(BulkIn, block, received), ResultStatus::ok);
	if (received == 0) {
		return;
	}

	UsbNcmNtbLimits limits;
	limits.maxNtbSize = 2048;
	limits.maxDatagrams = 0;
	limits.maxDatagramSize = usbCdcMaxSegmentSize;
	auto visit = [&run](std::span<const uint8> frame) {
		Mix(run.outcome.hostHash, frame);
		run.outcome.hostFrames++;
	};
	SIM_EXPECT_EQ(UsbNcmNtb16ForEachDatagram(std::span<const uint8>(block).first(received), limits, visit), UsbNcmNtb16Status::ok);
}


// The host takes the notification endpoint's data when it has some.
void HostReadNotify(Run& run) {
	if (!run.fixture.sim.HasArmedTransfer(NotifyIn) || run.fixture.sim.IsStalled(NotifyIn)) {
		return;
	}

	std::array<uint8, 64> notification{};
	uint32 received = 0;
	SIM_EXPECT_EQ(run.fixture.sim.HostIn(NotifyIn, notification, received), ResultStatus::ok);
}


// The host sends one block of one to three frames on the OUT endpoint, when the endpoint is armed. The random values are drawn first, so a
// run draws the same numbers whatever the device does.
void HostSendBlock(Run& run) {
	std::array<uint8, 2048> block{};
	UsbNcmNtbParameters parameters;
	UsbNcmNtb16Builder<> builder(std::span<uint8>(block), parameters);
	UsbNcmNtbLimits limits;
	limits.maxNtbSize = 2048;
	limits.maxDatagrams = 0;
	limits.maxDatagramSize = usbCdcMaxSegmentSize;
	builder.SetSequence(run.hostSequence);
	SIM_EXPECT(builder.Reset(limits));

	uint32 frames = 1 + run.random.Next() % 3;
	for (uint32 index = 0; index < frames; index++) {
		std::array<uint8, 120> frame{};
		uint32 length = 14 + run.random.Next() % 100;
		for (uint32 byte = 0; byte < length; byte++) {
			frame[byte] = static_cast<uint8>(run.random.Next());
		}

		static_cast<void>(builder.TryAdd(std::span<const uint8>(frame).first(length)));
	}

	uint32 length = builder.Finish();
	if (length == 0 || !run.fixture.sim.HasArmedTransfer(BulkOut)) {
		return;
	}

	run.hostSequence++;
	SIM_EXPECT(run.fixture.sim.HostOut(BulkOut, std::span<const uint8>(block).first(length)).IsOk());
}


// The application sends one to four frames. A refused frame (busy, or notReady with the link down) is not counted as accepted.
void AppSendFrames(Run& run, uint32 count) {
	for (uint32 index = 0; index < count; index++) {
		std::array<uint8, 120> frame{};
		uint32 length = 14 + run.random.Next() % 100;
		for (uint32 byte = 0; byte < length; byte++) {
			frame[byte] = static_cast<uint8>(run.random.Next());
		}

		ResultStatus status = run.fixture.function.SendFrame(std::span<const uint8>(frame).first(length));
		if (status == ResultStatus::ok) {
			run.outcome.accepted++;
		} else if (status == ResultStatus::busy) {
			run.outcome.queueFull++;
		} else if (status == ResultStatus::notReady) {
			run.outcome.linkDown++;
		}
	}
}


// Sets the host's halt of an endpoint, or clears it when the host has set it.
void ToggleHalt(Run& run, uint8 endpoint) {
	bool halted = run.fixture.sim.IsStalled(endpoint);
	uint8 request = halted ? 1 : 3;
	static_cast<void>(SimHost::Control(run.fixture.sim, SimHost::MakeSetup(0x02, request, 0x0000, endpoint, 0)));
}


// One step of the random run: one event from the host, the application or the bus, then the thread's pass if it wakes.
void Step(Run& run) {
	uint32 roll = run.random.Next() % 1000;
	uint32 choice = run.random.Next();
	if (roll < 250) {
		HostSendBlock(run);
	} else if (roll < 500) {
		HostReadIn(run);
	} else if (roll < 560) {
		HostReadNotify(run);
	} else if (roll < 800) {
		AppSendFrames(run, 1 + choice % 4);
	} else if (roll < 830) {
		static_cast<void>(run.fixture.SelectAlternate(static_cast<uint16>(choice % 2)));
		run.outcome.alternateSettings++;
	} else if (roll < 850) {
		run.fixture.function.SetLinkUp(choice % 2 == 0);
		run.outcome.linkChanges++;
	} else if (roll < 870) {
		const std::array<uint8, 3> endpoints = { BulkIn, BulkOut, NotifyIn };
		ToggleHalt(run, endpoints[choice % endpoints.size()]);
		run.outcome.halts++;
	} else if (roll < 880) {
		run.fixture.sim.InjectBusReset();
		run.fixture.Enumerate();
		run.configured = true;
		run.outcome.resets++;
	} else if (roll < 885) {
		static_cast<void>(run.fixture.Deconfigure());
		run.configured = false;
		run.outcome.deconfigurations++;
	}

	if (ThreadWakes(run)) {
		Pass(run);
	}
}


// Runs one random scenario of the given length, with the policy. At the end the host clears its halts, the data path is open with the link
// up, and the host and the thread go on as long as either has work. Then the conservation of the frames is checked: every accepted frame
// is sent or dropped, and every sent frame reached the host, and no received frame waits.
Outcome RunScenario(uint32 seed, Policy policy) {
	constexpr uint32 steps = 400;
	NcmFixture fixture;
	ServiceCounter counter;
	Outcome outcome;
	Random random{ seed };
	Run run{ fixture, counter, policy, outcome, random };

	SIM_EXPECT_EQ(fixture.function.SetServiceHandler(CounterDelegate(counter)), ResultStatus::ok);
	fixture.Configure();
	SIM_EXPECT_EQ(fixture.SelectAlternate(1), ResultStatus::ok);
	// The caller makes one pass after installing, as the contract says.
	Pass(run);

	for (uint32 step = 0; step < steps; step++) {
		Step(run);
	}

	const std::array<uint8, 3> endpoints = { BulkIn, BulkOut, NotifyIn };
	for (uint8 endpoint : endpoints) {
		if (fixture.sim.IsStalled(endpoint)) {
			static_cast<void>(SimHost::Control(fixture.sim, SimHost::MakeSetup(0x02, 1, 0x0000, endpoint, 0)));
		}
	}

	if (!run.configured) {
		fixture.Enumerate();
	}

	SIM_EXPECT_EQ(fixture.SelectAlternate(1), ResultStatus::ok);
	fixture.function.SetLinkUp(true);
	if (ThreadWakes(run)) {
		Pass(run);
	}

	for (uint32 round = 0; round < 64; round++) {
		HostReadIn(run);
		HostReadNotify(run);
		if (ThreadWakes(run)) {
			Pass(run);
		}
	}

	NcmTest::Function::Counters counters = fixture.function.GetCounters();
	outcome.counters = counters;
	SIM_EXPECT(fixture.function.PeekFrame().empty());
	SIM_EXPECT_EQ(counters.framesSent + counters.framesDroppedSend, outcome.accepted);
	SIM_EXPECT_EQ(outcome.hostFrames, counters.framesSent);
	SIM_EXPECT_EQ(fixture.device.GetErrorCount(), 0);
	SIM_EXPECT(counters.framesSent > 0);
	SIM_EXPECT(counters.framesReceived > 0);
	SIM_EXPECT(counter.calls > 0);
	return outcome;
}


// Test 17: the same random run with each policy gives the same frames in the same order, with the same counts, and no frame waits at the
// end. Three seeds.
void TestRandomRunSameFramesWithOrWithoutService() {
	const std::array<uint32, 3> seeds = { 0x13579BDFU, 0x2468ACE1U, 0x0BADF00DU };
	Outcome totals;
	for (uint32 seed : seeds) {
		Outcome always = RunScenario(seed, Policy::Always);
		Outcome onService = RunScenario(seed, Policy::OnService);
		totals.resets += always.resets;
		totals.deconfigurations += always.deconfigurations;
		totals.alternateSettings += always.alternateSettings;
		totals.linkChanges += always.linkChanges;
		totals.halts += always.halts;
		totals.queueFull += always.queueFull;
		totals.linkDown += always.linkDown;
		SIM_EXPECT_EQ(onService.hostFrames, always.hostFrames);
		SIM_EXPECT_EQ(onService.hostHash, always.hostHash);
		SIM_EXPECT_EQ(onService.appFrames, always.appFrames);
		SIM_EXPECT_EQ(onService.appHash, always.appHash);
		SIM_EXPECT_EQ(onService.accepted, always.accepted);
		SIM_EXPECT_EQ(onService.counters.framesSent, always.counters.framesSent);
		SIM_EXPECT_EQ(onService.counters.framesDroppedSend, always.counters.framesDroppedSend);
		SIM_EXPECT_EQ(onService.counters.framesReceived, always.counters.framesReceived);
		SIM_EXPECT_EQ(onService.counters.framesDroppedReceive, always.counters.framesDroppedReceive);
	}

	// The runs reached each kind of event, so that the comparison covers them.
	SIM_EXPECT(totals.resets > 0);
	SIM_EXPECT(totals.deconfigurations > 0);
	SIM_EXPECT(totals.alternateSettings > 0);
	SIM_EXPECT(totals.linkChanges > 0);
	SIM_EXPECT(totals.halts > 0);
	SIM_EXPECT(totals.queueFull > 0);
	SIM_EXPECT(totals.linkDown > 0);
}


}


int main() {
	TestCompleteOutBlockCallsService();
	TestOutZeroLengthPacketCallsService();
	TestOutHaltClearCallsService();
	TestInTransferEndCallsService();
	TestInHaltClearCallsService();
	TestNotificationEndCallsService();
	TestNotificationHaltClearCallsService();
	TestAlternateOneCallsService();
	TestAlternateZeroCallsService();
	TestBusResetCallsService();
	TestDeconfigureCallsService();
	TestLinkChangeCallsService();
	TestQueuedFrameCallsService();
	TestNoHandlerRunsSession();
	TestRemovedHandlerIsNotCalled();
	TestHandlerRefusedOnceConfigured();
	TestRandomRunSameFramesWithOrWithoutService();
	return SimTest::Finish("TestNcmService");
}
