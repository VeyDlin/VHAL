#include <VHAL.h>
#include <driver/rmt_tx.h>
#include <Adapter/Port/ESP32/Common/RmtAdapterESP.h>
#include <cstdio>
#include <string>
#include <vector>

// Host tests of RmtAdapterESP against the RMT stub in shim/driver. The stub models the calls of the ESP-IDF RMT TX driver that the
// adapter makes, records them, and ends a transaction when the test asks, as the interrupt does. The tests check the values the
// adapter configures, the order of its calls, the frame it queues, the status it returns and the state it keeps.


namespace {


int failureCount = 0;
int completeCount = 0;


void ExpectTrue(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestRmtAdapterESP.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define RMT_TRUE(condition) ExpectTrue((condition), #condition, __LINE__)


void ResetDriver() {
	rmtStubRegistry = {};
	completeCount = 0;
}


void ClearCalls() {
	rmtStubRegistry.calls.clear();
	rmtStubRegistry.transmits.clear();
}


void CountComplete() {
	completeCount++;
}


// The timing of a WS2812B-like part at 20 MHz: zero 350 ns high and 950 ns low, one 700 ns high and 600 ns low, reset 300 us.
RmtAdapter::Parameters MakeParameters() {
	RmtAdapter::Parameters params;
	params.pin = 4;
	params.resolutionHz = 20000000U;
	params.timing.zero.highNanoseconds = 350U;
	params.timing.zero.lowNanoseconds = 950U;
	params.timing.one.highNanoseconds = 700U;
	params.timing.one.lowNanoseconds = 600U;
	params.timing.resetMicroseconds = 300U;
	return params;
}


// The last encoder of the kind that the adapter created (1 for a bytes encoder, 2 for a copy encoder). A missing one has a null handle.
RmtEncoderRecord LastEncoder(int kind) {
	RmtEncoderRecord found;
	for (const RmtEncoderRecord& record : rmtStubRegistry.encoderRecords) {
		if (record.kind == kind) {
			found = record;
		}
	}
	return found;
}


int CountEncoders(int kind) {
	int count = 0;
	for (const RmtEncoderRecord& record : rmtStubRegistry.encoderRecords) {
		if (record.kind == kind) {
			count++;
		}
	}
	return count;
}


int CountCalls(const std::string& name) {
	int count = 0;
	for (const std::string& call : rmtStubRegistry.calls) {
		if (call == name) {
			count++;
		}
	}
	return count;
}


// The position of the first call with this name, or -1 when it was not made.
int IndexOfCall(const std::string& name) {
	for (std::size_t i = 0; i < rmtStubRegistry.calls.size(); i++) {
		if (rmtStubRegistry.calls[i] == name) {
			return static_cast<int>(i);
		}
	}
	return -1;
}


// A parameter set the adapter must refuse before any call of the driver.
void ExpectRefused(const RmtAdapter::Parameters& params, ResultStatus expected) {
	ResetDriver();
	RmtAdapterESP adapter;
	RMT_TRUE(adapter.SetParameters(params) == expected);
	RMT_TRUE(rmtStubRegistry.calls.empty());
}


// Ticks of the timing at 20 MHz: 7, 19, 14 and 12 for the bit halves, and 6000 for the 300 us reset, which is one symbol of
// two 3000-tick halves.
void TestTicksOfTheTiming() {
	ResetDriver();
	RmtAdapterESP adapter;
	RMT_TRUE(adapter.SetParameters(MakeParameters()) == ResultStatus::ok);

	RmtChannelRecord channel = rmtStubRegistry.channelRecords.back();
	RMT_TRUE(channel.gpio == 4);
	RMT_TRUE(channel.resolutionHz == 20000000U);
	RMT_TRUE(channel.memBlockSymbols == 64U);
	RMT_TRUE(channel.transQueueDepth == 2U);
	RMT_TRUE(!channel.withDma);

	RmtEncoderRecord bytes = LastEncoder(1);
	RMT_TRUE(bytes.bit0.level0 == 1);
	RMT_TRUE(bytes.bit0.duration0 == 7);
	RMT_TRUE(bytes.bit0.level1 == 0);
	RMT_TRUE(bytes.bit0.duration1 == 19);
	RMT_TRUE(bytes.bit1.level0 == 1);
	RMT_TRUE(bytes.bit1.duration0 == 14);
	RMT_TRUE(bytes.bit1.level1 == 0);
	RMT_TRUE(bytes.bit1.duration1 == 12);
	RMT_TRUE(bytes.msbFirst == 1U);

	const uint8 frame[1] = {0xA5U};
	RMT_TRUE(adapter.Transmit(frame, 1) == ResultStatus::ok);
	RMT_TRUE(rmtStubRegistry.transmits.size() == 2U);
	const rmt_symbol_word_t* reset = static_cast<const rmt_symbol_word_t*>(rmtStubRegistry.transmits[1].payload);
	RMT_TRUE(reset->level0 == 0);
	RMT_TRUE(reset->duration0 == 3000);
	RMT_TRUE(reset->level1 == 0);
	RMT_TRUE(reset->duration1 == 3000);
}


// A duration is rounded to the nearest tick, not cut: 374 ns is 7.48 ticks and gives 7, 376 ns is 7.52 ticks and gives 8.
void TestDurationsRoundToNearest() {
	ResetDriver();
	RmtAdapter::Parameters params = MakeParameters();
	params.timing.zero.highNanoseconds = 374U;
	params.timing.zero.lowNanoseconds = 376U;
	params.timing.one.highNanoseconds = 730U;
	params.timing.one.lowNanoseconds = 600U;
	RmtAdapterESP adapter;
	RMT_TRUE(adapter.SetParameters(params) == ResultStatus::ok);

	RmtEncoderRecord bytes = LastEncoder(1);
	RMT_TRUE(bytes.bit0.duration0 == 7);
	RMT_TRUE(bytes.bit0.duration1 == 8);
	RMT_TRUE(bytes.bit1.duration0 == 15);
}


void TestRefusedParameters() {
	RmtAdapter::Parameters params = MakeParameters();
	params.pin = -1;
	ExpectRefused(params, ResultStatus::invalidParameter);

	params = MakeParameters();
	params.timing.zero.highNanoseconds = 0U;
	ExpectRefused(params, ResultStatus::invalidParameter);

	// 20 ns is 0.4 ticks at 20 MHz, which rounds to zero.
	params = MakeParameters();
	params.timing.zero.lowNanoseconds = 20U;
	ExpectRefused(params, ResultStatus::invalidParameter);

	// 1638400 ns is 32768 ticks, one above the 15-bit limit.
	params = MakeParameters();
	params.timing.one.highNanoseconds = 1638400U;
	ExpectRefused(params, ResultStatus::invalidParameter);

	// 3277 us is 65540 ticks, above two halves of 32767.
	params = MakeParameters();
	params.timing.resetMicroseconds = 3277U;
	ExpectRefused(params, ResultStatus::invalidParameter);

	params = MakeParameters();
	params.memorySymbols = 63U;
	ExpectRefused(params, ResultStatus::invalidParameter);

	params = MakeParameters();
	params.memorySymbols = 62U;
	ExpectRefused(params, ResultStatus::invalidParameter);

	// At 100 kHz a 10 us bit half is one tick, but a 1 us reset is 0.1 ticks, which rounds to zero.
	params = MakeParameters();
	params.resolutionHz = 100000U;
	params.timing.zero.highNanoseconds = 10000U;
	params.timing.zero.lowNanoseconds = 10000U;
	params.timing.one.highNanoseconds = 10000U;
	params.timing.one.lowNanoseconds = 10000U;
	params.timing.resetMicroseconds = 1U;
	ExpectRefused(params, ResultStatus::invalidParameter);

	// The largest accepted values: 32767 ticks for a bit half and 65520 ticks for the reset, with 64 symbols.
	ResetDriver();
	params = MakeParameters();
	params.timing.one.highNanoseconds = 1638350U;
	params.timing.resetMicroseconds = 3276U;
	RmtAdapterESP adapter;
	RMT_TRUE(adapter.SetParameters(params) == ResultStatus::ok);
	RMT_TRUE(LastEncoder(1).bit1.duration0 == 32767);
}


void TestDmaOnAChipWithoutIt() {
	RmtAdapter::Parameters params = MakeParameters();
	params.useDma = true;
	ExpectRefused(params, ResultStatus::notSupported);
}


void TestTransmitQueuesBytesAndReset() {
	ResetDriver();
	RmtAdapterESP adapter;
	RMT_TRUE(adapter.SetParameters(MakeParameters()) == ResultStatus::ok);
	ClearCalls();

	const uint8 frame[3] = {0xA5U, 0x0FU, 0x01U};
	RMT_TRUE(adapter.Transmit(frame, 3) == ResultStatus::ok);
	RMT_TRUE(rmtStubRegistry.transmits.size() == 2U);

	RmtTransmitRecord first = rmtStubRegistry.transmits[0];
	RMT_TRUE(first.queued);
	RMT_TRUE(first.encoder == LastEncoder(1).handle);
	RMT_TRUE(first.payload == static_cast<const void*>(frame));
	RMT_TRUE(first.payloadBytes == 3U);
	RMT_TRUE(first.eotLevel == 0U);
	RMT_TRUE(first.queueNonblocking == 1U);

	RmtTransmitRecord reset = rmtStubRegistry.transmits[1];
	RMT_TRUE(reset.queued);
	RMT_TRUE(reset.encoder == LastEncoder(2).handle);
	RMT_TRUE(reset.payloadBytes == sizeof(rmt_symbol_word_t));
	RMT_TRUE(reset.eotLevel == 0U);

	RMT_TRUE(adapter.IsBusy());
}


void TestBusyUntilTheResetEnds() {
	ResetDriver();
	RmtAdapterESP adapter;
	adapter.SetOnComplete(CountComplete);
	RMT_TRUE(adapter.SetParameters(MakeParameters()) == ResultStatus::ok);

	const uint8 frame[1] = {0x80U};
	RMT_TRUE(adapter.Transmit(frame, 1) == ResultStatus::ok);

	RMT_TRUE(RmtStubFinishTransaction());
	RMT_TRUE(adapter.IsBusy());
	RMT_TRUE(completeCount == 0);

	RMT_TRUE(RmtStubFinishTransaction());
	RMT_TRUE(!adapter.IsBusy());
	RMT_TRUE(completeCount == 1);
}


void TestTransmitWhileBusy() {
	ResetDriver();
	RmtAdapterESP adapter;
	adapter.SetOnComplete(CountComplete);
	RMT_TRUE(adapter.SetParameters(MakeParameters()) == ResultStatus::ok);

	const uint8 frame[1] = {0x80U};
	RMT_TRUE(adapter.Transmit(frame, 1) == ResultStatus::ok);
	std::size_t queued = rmtStubRegistry.transmits.size();

	RMT_TRUE(adapter.Transmit(frame, 1) == ResultStatus::busy);
	RMT_TRUE(rmtStubRegistry.transmits.size() == queued);
	RMT_TRUE(rmtStubRegistry.inFlight.size() == 2U);
}


void TestWithoutAResetTime() {
	ResetDriver();
	RmtAdapter::Parameters params = MakeParameters();
	params.timing.resetMicroseconds = 0U;
	RmtAdapterESP adapter;
	adapter.SetOnComplete(CountComplete);
	RMT_TRUE(adapter.SetParameters(params) == ResultStatus::ok);
	RMT_TRUE(CountEncoders(2) == 0);

	const uint8 frame[1] = {0x80U};
	RMT_TRUE(adapter.Transmit(frame, 1) == ResultStatus::ok);
	RMT_TRUE(rmtStubRegistry.transmits.size() == 1U);

	RMT_TRUE(RmtStubFinishTransaction());
	RMT_TRUE(!adapter.IsBusy());
	RMT_TRUE(completeCount == 1);
}


void TestSecondParametersFreeTheFirst() {
	ResetDriver();
	RmtAdapterESP adapter;
	RMT_TRUE(adapter.SetParameters(MakeParameters()) == ResultStatus::ok);
	RMT_TRUE(rmtStubRegistry.liveHandles == 3);
	ClearCalls();

	RMT_TRUE(adapter.SetParameters(MakeParameters()) == ResultStatus::ok);
	RMT_TRUE(rmtStubRegistry.liveHandles == 3);
	RMT_TRUE(CountCalls("rmt_del_channel") == 1);
	RMT_TRUE(CountCalls("rmt_del_encoder") == 2);
	RMT_TRUE(IndexOfCall("rmt_del_channel") < IndexOfCall("rmt_new_tx_channel"));
	RMT_TRUE(rmtStubRegistry.channelsAvailable == 7);
}


// A failing step makes the adapter free what it made, so no handle is left and the next SetParameters works.
void TestFailureFreesEverything() {
	const char* failing[4] = {
		"rmt_tx_register_event_callbacks",
		"rmt_new_bytes_encoder",
		"rmt_new_copy_encoder",
		"rmt_enable",
	};
	for (const char* name : failing) {
		ResetDriver();
		RmtAdapterESP adapter;
		rmtStubRegistry.failCall = name;
		RMT_TRUE(adapter.SetParameters(MakeParameters()) == ResultStatus::error);
		RMT_TRUE(rmtStubRegistry.liveHandles == 0);
		RMT_TRUE(rmtStubRegistry.channelsAvailable == 8);
		RMT_TRUE(adapter.Transmit(nullptr, 0) == ResultStatus::noInit);

		RMT_TRUE(adapter.SetParameters(MakeParameters()) == ResultStatus::ok);
		RMT_TRUE(rmtStubRegistry.liveHandles == 3);
	}

	ResetDriver();
	RmtAdapterESP adapter;
	rmtStubRegistry.channelsAvailable = 0;
	RMT_TRUE(adapter.SetParameters(MakeParameters()) == ResultStatus::notAvailable);
	RMT_TRUE(rmtStubRegistry.liveHandles == 0);
}


void TestDeinitializationDuringAFrame() {
	ResetDriver();
	RmtAdapterESP adapter;
	adapter.SetOnComplete(CountComplete);
	RMT_TRUE(adapter.SetParameters(MakeParameters()) == ResultStatus::ok);

	const uint8 frame[1] = {0x80U};
	RMT_TRUE(adapter.Transmit(frame, 1) == ResultStatus::ok);
	ClearCalls();

	RMT_TRUE(adapter.Deinitialization() == ResultStatus::ok);
	RMT_TRUE(rmtStubRegistry.liveHandles == 0);
	RMT_TRUE(!adapter.IsBusy());
	RMT_TRUE(IndexOfCall("rmt_tx_register_event_callbacks") < IndexOfCall("rmt_disable"));
	RMT_TRUE(IndexOfCall("rmt_disable") < IndexOfCall("rmt_del_channel"));

	RMT_TRUE(!RmtStubFinishTransaction());
	RMT_TRUE(completeCount == 0);
	RMT_TRUE(adapter.Transmit(frame, 1) == ResultStatus::noInit);
}


void TestWait() {
	ResetDriver();
	RmtAdapterESP adapter;
	RMT_TRUE(adapter.SetParameters(MakeParameters()) == ResultStatus::ok);

	const uint8 frame[1] = {0x80U};
	RMT_TRUE(adapter.Transmit(frame, 1) == ResultStatus::ok);
	RMT_TRUE(adapter.Wait(5U) == ResultStatus::timeout);

	RMT_TRUE(RmtStubFinishTransaction());
	RMT_TRUE(RmtStubFinishTransaction());
	RMT_TRUE(adapter.Wait(5U) == ResultStatus::ok);
}


void TestCallsBeforeParameters() {
	ResetDriver();
	RmtAdapterESP adapter;
	const uint8 frame[1] = {0x80U};
	RMT_TRUE(adapter.Transmit(frame, 1) == ResultStatus::noInit);
	RMT_TRUE(adapter.Wait(0U) == ResultStatus::noInit);
	RMT_TRUE(!adapter.IsBusy());
	RMT_TRUE(rmtStubRegistry.calls.empty());
}


void TestTransmitRefusesEmptyData() {
	ResetDriver();
	RmtAdapterESP adapter;
	RMT_TRUE(adapter.SetParameters(MakeParameters()) == ResultStatus::ok);
	ClearCalls();

	const uint8 frame[1] = {0x80U};
	RMT_TRUE(adapter.Transmit(frame, 0U) == ResultStatus::invalidParameter);
	RMT_TRUE(adapter.Transmit(nullptr, 1U) == ResultStatus::invalidParameter);
	RMT_TRUE(rmtStubRegistry.transmits.empty());
	RMT_TRUE(!adapter.IsBusy());
}


// The reset cannot be queued: the status is returned, the bytes still end, and onComplete runs once, when they end.
void TestSecondQueueFailureEndsTheFrame() {
	ResetDriver();
	RmtAdapterESP adapter;
	adapter.SetOnComplete(CountComplete);
	RMT_TRUE(adapter.SetParameters(MakeParameters()) == ResultStatus::ok);
	rmtStubRegistry.failTransmitNumber = 2;

	const uint8 frame[1] = {0x80U};
	RMT_TRUE(adapter.Transmit(frame, 1) == ResultStatus::error);
	RMT_TRUE(adapter.IsBusy());
	RMT_TRUE(completeCount == 0);

	RMT_TRUE(RmtStubFinishTransaction());
	RMT_TRUE(!adapter.IsBusy());
	RMT_TRUE(completeCount == 1);
}


void TestDestructorFreesWhenInitialized() {
	ResetDriver();
	{
		RmtAdapterESP adapter;
		RMT_TRUE(adapter.SetParameters(MakeParameters()) == ResultStatus::ok);
		RMT_TRUE(rmtStubRegistry.liveHandles == 3);
	}
	RMT_TRUE(rmtStubRegistry.liveHandles == 0);
}


}


int main() {
	TestTicksOfTheTiming();
	TestDurationsRoundToNearest();
	TestRefusedParameters();
	TestDmaOnAChipWithoutIt();
	TestTransmitQueuesBytesAndReset();
	TestBusyUntilTheResetEnds();
	TestTransmitWhileBusy();
	TestWithoutAResetTime();
	TestSecondParametersFreeTheFirst();
	TestFailureFreesEverything();
	TestDeinitializationDuringAFrame();
	TestWait();
	TestCallsBeforeParameters();
	TestTransmitRefusesEmptyData();
	TestSecondQueueFailureEndsTheFrame();
	TestDestructorFreesWhenInitialized();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestRmtAdapterESP: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestRmtAdapterESP: all checks passed\n");
	return 0;
}
