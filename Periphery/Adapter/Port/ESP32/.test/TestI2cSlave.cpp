#include <VHAL.h>
#include <driver/i2c_slave.h>
#include <freertos/task.h>
#include <hal/i2c_ll.h>
#include <Adapter/Port/ESP32/Common/I2cAdapterESP.h>
#include <atomic>
#include <cstddef>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

// Host tests for slave mode on the ESP32 I2C adapter, against the version 2 driver model in shim/driver/i2c_slave.h and the LL model
// in shim/hal/i2c_ll.h. The test fires the driver's interrupts: a read is an address match (I2cSlaveStubRaiseRequest), and a write is a
// receive (I2cSlaveStubRaiseReceive), or a receive followed by a read address match in the same interrupt, a repeated START
// (I2cSlaveStubRaiseRepeatedStart). The hook log records the callbacks the adapter makes into the user, in order. The TX FIFO, the
// stretch and the LL calls are in i2cHardwareStub, and the driver's own events are in the same list of calls.
// The builds without the version 2 driver, or without the stretch cause, are in TestI2cSlaveV2Off.cpp and TestI2cSlaveNoStretchCause.cpp.

namespace {


// What the address-match callback does at each match, in the order the matches come. Pass lets the transfer go on.
enum class MatchAction { Pass, Hold, Stop, RaiseRead, BlockReplay };


// The task that owns a replay, and another task that stops the listen during it. The shim's task handles are only addresses.
char replayOwnerTask = 0;
char secondOwnerTask = 0;
char otherTask = 0;
std::thread firstReplayThread;
std::thread secondReplayThread;


// The replay thread waits in its callback until the test releases it, so the test can start a stop while the replay runs.
std::atomic<bool> replayInCallback{ false };
std::atomic<bool> releaseReplay{ false };


// The FIFO length the adapter fills (SOC_I2C_FIFO_LEN), and the largest write it can hold while a write is deferred (the adapter's
// deferred buffer, I2cAdapterESP.h). The test writes one byte more than the buffer to check the drop.
constexpr std::size_t fifoLength = SOC_I2C_FIFO_LEN;
constexpr std::size_t deferredCapacity = 64;


int failureCount = 0;
std::vector<std::string> hookLog;
std::vector<MatchAction> matchPlan;
std::size_t matchIndex = 0;
I2cAdapterESP *slave = nullptr;
ResultStatus holdStatus = ResultStatus::notSupported;
std::size_t fillCalls = 0;
uint8 nextFillByte = 0x10;
bool stopOnFill = false;
int sleepCalls = 0;


void ExpectTrue(bool condition, const char *expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestI2cSlave.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define I2C_TRUE(condition) ExpectTrue((condition), #condition, __LINE__)


void PrintList(const char *title, const std::vector<std::string> &list) {
	std::fprintf(stderr, "  %s:", title);
	for (const std::string &entry : list) {
		std::fprintf(stderr, " [%s]", entry.c_str());
	}
	std::fprintf(stderr, "\n");
}


void ExpectLog(const std::vector<std::string> &expected, int line) {
	if (hookLog != expected) {
		failureCount++;
		std::fprintf(stderr, "TestI2cSlave.cpp:%d: the hook log differs\n", line);
		PrintList("expected", expected);
		PrintList("actual", hookLog);
	}
}


void ExpectCalls(const std::vector<std::string> &expected, int line) {
	if (i2cHardwareStub.calls != expected) {
		failureCount++;
		std::fprintf(stderr, "TestI2cSlave.cpp:%d: the driver and LL calls differ\n", line);
		PrintList("expected", expected);
		PrintList("actual", i2cHardwareStub.calls);
	}
}


std::string ReadEntry(uint8 data) {
	return "read:" + std::to_string(data);
}


void ResetStub() {
	i2cHardwareStub = I2cHardwareStub();
	i2cSlaveDriverStub = I2cSlaveDriverStub();
	hookLog.clear();
	matchPlan.clear();
	matchIndex = 0;
	holdStatus = ResultStatus::notSupported;
	fillCalls = 0;
	nextFillByte = 0x10;
	stopOnFill = false;
	slave = nullptr;
	sleepCalls = 0;
	freertosCurrentTask = nullptr;
	System::rtosDelayMsHandle = nullptr;
	replayInCallback = false;
	releaseReplay = false;
}


void ClearCalls() {
	i2cHardwareStub.calls.clear();
}


MatchAction NextMatchAction() {
	if (matchIndex >= matchPlan.size()) {
		return MatchAction::Pass;
	}

	return matchPlan[matchIndex++];
}


void OnAddressMatch(bool isRead) {
	hookLog.push_back(isRead ? "match:r" : "match:w");

	MatchAction action = NextMatchAction();
	if (action == MatchAction::Hold) {
		holdStatus = slave->HoldSlave();
	}
	if (action == MatchAction::Stop) {
		slave->SetSlaveListen(false);
	}
	if (action == MatchAction::RaiseRead) {
		// A read arrives while the thread is in the replay: the interrupt runs inside this callback.
		I2cSlaveStubRaiseRequest();
	}
	if (action == MatchAction::BlockReplay) {
		// The replay is in its callback. It stays here until the test releases it, while another task stops the listen.
		replayInCallback = true;
		while (!releaseReplay) {
			std::this_thread::yield();
		}
	}
}


uint8 OnFillByte() {
	fillCalls++;
	if (stopOnFill && fillCalls == 1) {
		slave->SetSlaveListen(false);
	}
	return nextFillByte++;
}


std::size_t CountCalls(const char *name) {
	std::size_t count = 0;
	for (const std::string &call : i2cHardwareStub.calls) {
		if (call == name) {
			count++;
		}
	}

	return count;
}


bool CallsContain(const char *name) {
	for (const std::string &call : i2cHardwareStub.calls) {
		if (call == name) {
			return true;
		}
	}

	return false;
}


// Puts the adapter in slave mode at address 0x42, hooks its callbacks and turns the listen on. The calls of the setup are cleared.
void StartSlave(I2cAdapterESP &adapter) {
	slave = &adapter;

	I2cAdapterESP::Parameters parameters;
	parameters.mode = I2cAdapterESP::Mode::Slave;
	parameters.slaveAddress = 0x42;
	I2C_TRUE(adapter.SetParameters(parameters) == ResultStatus::ok);

	adapter.SetOnSlaveAddressMatch([](bool isRead) {
		OnAddressMatch(isRead);
	});
	adapter.SetOnSlaveRead([](uint8 data) {
		hookLog.push_back(ReadEntry(data));
	});
	adapter.SetOnSlaveWrite([]() -> uint8 {
		return OnFillByte();
	});
	adapter.SetOnSlaveStop([](bool wasRead) {
		hookLog.push_back(wasRead ? "stop:r" : "stop:w");
	});
	adapter.SetOnSlaveEndTransfer([]() {
		hookLog.push_back("end");
	});
	adapter.SetOnError([](I2cAdapterESP::Error error) {
		hookLog.push_back(error == I2cAdapterESP::Error::OverUnderRun ? "error:OverUnderRun" : "error:other");
	});

	I2C_TRUE(adapter.SetSlaveListen(true) == ResultStatus::ok);
	ClearCalls();
}


// A read: the address match, the TX FIFO is reset, filled with SOC_I2C_FIFO_LEN bytes and the stretch is cleared, in that order.
void TestReadFillsFifoAndClearsStretch() {
	ResetStub();
	I2cAdapterESP adapter(I2C_NUM_0, 4, 5);
	StartSlave(adapter);

	I2cSlaveStubRaiseRequest();

	ExpectCalls({
		"driver:on_request",
		"i2c_ll_slave_get_read_write_status",
		"i2c_ll_txfifo_rst",
		"i2c_ll_write_txfifo:" + std::to_string(fifoLength),
		"i2c_ll_slave_enable_tx_it",
		"i2c_ll_slave_clear_stretch"
	}, __LINE__);
	I2C_TRUE(fillCalls == fifoLength);
	I2C_TRUE(i2cHardwareStub.txFifo.size() == fifoLength);
	I2C_TRUE(!i2cHardwareStub.txFifo.empty() && i2cHardwareStub.txFifo.front() == 0x10);
	I2C_TRUE(!i2cHardwareStub.txFifo.empty() && i2cHardwareStub.txFifo.back() == static_cast<uint8>(0x10 + fifoLength - 1));
	I2C_TRUE(!i2cHardwareStub.stretched);
	ExpectLog({"match:r"}, __LINE__);
}


// A read that the master does not finish leaves bytes in the FIFO. The next read resets the FIFO before it fills, so the old bytes
// are not sent again.
void TestTxFifoResetBeforeFill() {
	ResetStub();
	I2cAdapterESP adapter(I2C_NUM_0, 4, 5);
	StartSlave(adapter);

	I2cSlaveStubRaiseRequest();
	ClearCalls();
	I2cSlaveStubRaiseRequest();

	ExpectCalls({
		"driver:on_request",
		"i2c_ll_slave_get_read_write_status",
		"i2c_ll_txfifo_rst",
		"i2c_ll_write_txfifo:" + std::to_string(fifoLength),
		"i2c_ll_slave_enable_tx_it",
		"i2c_ll_slave_clear_stretch"
	}, __LINE__);
	I2C_TRUE(i2cHardwareStub.txFifo.size() == fifoLength);
	I2C_TRUE(!i2cHardwareStub.txFifo.empty() && i2cHardwareStub.txFifo.front() == static_cast<uint8>(0x10 + fifoLength));
}


// A write without a hold: the address match, the bytes, then the Stop and the end of the transfer.
void TestWriteCallbacks() {
	ResetStub();
	I2cAdapterESP adapter(I2C_NUM_0, 4, 5);
	StartSlave(adapter);

	I2cSlaveStubRaiseReceive({0xA1, 0xA2}, false);

	ExpectLog({"match:w", ReadEntry(0xA1), ReadEntry(0xA2), "stop:w", "end"}, __LINE__);
	ExpectCalls({"driver:on_receive", "i2c_ll_slave_get_read_write_status"}, __LINE__);
	I2C_TRUE(fillCalls == 0);
}


// A write followed by a read in the same interrupt: the write has no Stop, and the read is served after it.
void TestRepeatedStartWriteThenRead() {
	ResetStub();
	I2cAdapterESP adapter(I2C_NUM_0, 4, 5);
	StartSlave(adapter);

	I2cSlaveStubRaiseRepeatedStart({0xB1});

	ExpectLog({"match:w", ReadEntry(0xB1), "match:r"}, __LINE__);
	I2C_TRUE(i2cHardwareStub.txFifo.size() == fifoLength);
	I2C_TRUE(!i2cHardwareStub.stretched);
}


// A held write: the bytes are not delivered at the match. The hold is the adapter's own copy, since the bus cannot be held on receive.
void TestHoldWriteDefersDelivery() {
	ResetStub();
	I2cAdapterESP adapter(I2C_NUM_0, 4, 5);
	StartSlave(adapter);
	matchPlan = {MatchAction::Hold};

	I2cSlaveStubRaiseReceive({0xC1, 0xC2}, false);

	I2C_TRUE(holdStatus == ResultStatus::ok);
	ExpectLog({"match:w"}, __LINE__);
	I2C_TRUE(adapter.HoldSlave() == ResultStatus::busy);
	I2C_TRUE(adapter.SupportsSlaveHold());
}


// ReleaseSlave replays the write: its address match a second time, which passes, then the bytes, the Stop and the end.
void TestReleaseDeliversWrite() {
	ResetStub();
	I2cAdapterESP adapter(I2C_NUM_0, 4, 5);
	StartSlave(adapter);
	matchPlan = {MatchAction::Hold, MatchAction::Pass};

	I2cSlaveStubRaiseReceive({0xC1, 0xC2}, false);
	I2C_TRUE(adapter.ReleaseSlave() == ResultStatus::ok);

	ExpectLog({"match:w", "match:w", ReadEntry(0xC1), ReadEntry(0xC2), "stop:w", "end"}, __LINE__);
}


// A held write followed by a held read. The first release delivers the write, and the read's match holds again. The second release
// serves the read. The stretch stays on until the read is served.
void TestHeldWriteThenReadHoldsBoth() {
	ResetStub();
	I2cAdapterESP adapter(I2C_NUM_0, 4, 5);
	StartSlave(adapter);
	matchPlan = {MatchAction::Hold, MatchAction::Pass, MatchAction::Hold, MatchAction::Pass};

	I2cSlaveStubRaiseRepeatedStart({0xD1});
	ExpectLog({"match:w"}, __LINE__);

	I2C_TRUE(adapter.ReleaseSlave() == ResultStatus::ok);
	ExpectLog({"match:w", "match:w", ReadEntry(0xD1), "match:r"}, __LINE__);
	I2C_TRUE(i2cHardwareStub.stretched);
	I2C_TRUE(i2cHardwareStub.txFifo.empty());

	I2C_TRUE(adapter.ReleaseSlave() == ResultStatus::ok);
	ExpectLog({"match:w", "match:w", ReadEntry(0xD1), "match:r", "match:r"}, __LINE__);
	I2C_TRUE(!i2cHardwareStub.stretched);
	I2C_TRUE(i2cHardwareStub.txFifo.size() == fifoLength);
}


// A second write while the first is deferred is dropped before any callback, and the error is reported. The deferred write is still
// delivered by the release.
void TestSecondWriteWhileDeferredIsDropped() {
	ResetStub();
	I2cAdapterESP adapter(I2C_NUM_0, 4, 5);
	StartSlave(adapter);
	matchPlan = {MatchAction::Hold};

	I2cSlaveStubRaiseReceive({0xE1}, false);
	I2cSlaveStubRaiseReceive({0xE2, 0xE3}, false);
	ExpectLog({"match:w", "error:OverUnderRun"}, __LINE__);

	I2C_TRUE(adapter.ReleaseSlave() == ResultStatus::ok);
	ExpectLog({"match:w", "error:OverUnderRun", "match:w", ReadEntry(0xE1), "stop:w", "end"}, __LINE__);
}


// A write longer than the deferred buffer cannot be held. It ends with the error, and the transfer is ended with no Stop and no EndTransfer
// (ruling 35).
void TestOversizeHeldWriteIsDropped() {
	ResetStub();
	I2cAdapterESP adapter(I2C_NUM_0, 4, 5);
	StartSlave(adapter);
	matchPlan = {MatchAction::Hold};
	std::vector<uint8> oversize(deferredCapacity + 1, 0x55);

	I2cSlaveStubRaiseReceive(oversize, false);

	ExpectLog({"match:w", "error:OverUnderRun"}, __LINE__);
	I2C_TRUE(adapter.ReleaseSlave() == ResultStatus::ok);
	ExpectLog({"match:w", "error:OverUnderRun"}, __LINE__);
}


// An oversize write followed by a repeated START read: the error comes with no Stop between the write's match and the read's match.
void TestOversizeWriteThenRepeatedStartReadHasNoStop() {
	ResetStub();
	I2cAdapterESP adapter(I2C_NUM_0, 4, 5);
	StartSlave(adapter);
	matchPlan = {MatchAction::Hold, MatchAction::Pass};
	std::vector<uint8> oversize(deferredCapacity + 1, 0x55);

	I2cSlaveStubRaiseRepeatedStart(oversize);

	ExpectLog({"match:w", "error:OverUnderRun", "match:r"}, __LINE__);
	I2C_TRUE(fillCalls == fifoLength);
	I2C_TRUE(!i2cHardwareStub.stretched);
}


// A write of exactly the deferred capacity is held and delivered in full.
void TestHeldWriteAtCapacityIsDelivered() {
	ResetStub();
	I2cAdapterESP adapter(I2C_NUM_0, 4, 5);
	StartSlave(adapter);
	matchPlan = {MatchAction::Hold, MatchAction::Pass};
	std::vector<uint8> full(deferredCapacity, 0x66);

	I2cSlaveStubRaiseReceive(full, false);
	I2C_TRUE(adapter.ReleaseSlave() == ResultStatus::ok);

	I2C_TRUE(hookLog.size() == 2 + deferredCapacity + 2);
	I2C_TRUE(!hookLog.empty() && hookLog.back() == "end");
}


// A read whose match holds: nothing is filled and the stretch stays on, so the master waits.
void TestHoldReadKeepsStretch() {
	ResetStub();
	I2cAdapterESP adapter(I2C_NUM_0, 4, 5);
	StartSlave(adapter);
	matchPlan = {MatchAction::Hold};

	I2cSlaveStubRaiseRequest();

	ExpectCalls({"driver:on_request", "i2c_ll_slave_get_read_write_status"}, __LINE__);
	ExpectLog({"match:r"}, __LINE__);
	I2C_TRUE(holdStatus == ResultStatus::ok);
	I2C_TRUE(i2cHardwareStub.stretched);
	I2C_TRUE(i2cHardwareStub.txFifo.empty());
	I2C_TRUE(fillCalls == 0);
}


// The replay of a held read serves it: the second match passes, and the FIFO is filled and the stretch cleared.
void TestReleaseServesRead() {
	ResetStub();
	I2cAdapterESP adapter(I2C_NUM_0, 4, 5);
	StartSlave(adapter);
	matchPlan = {MatchAction::Hold, MatchAction::Pass};

	I2cSlaveStubRaiseRequest();
	ClearCalls();
	I2C_TRUE(adapter.ReleaseSlave() == ResultStatus::ok);

	ExpectLog({"match:r", "match:r"}, __LINE__);
	ExpectCalls({
		"i2c_ll_txfifo_rst",
		"i2c_ll_write_txfifo:" + std::to_string(fifoLength),
		"i2c_ll_slave_enable_tx_it",
		"i2c_ll_slave_clear_stretch"
	}, __LINE__);
	I2C_TRUE(fillCalls == fifoLength);
	I2C_TRUE(!i2cHardwareStub.stretched);
}


// The end of a read is reported at the next event, because the driver gives no callback when a read completes on this chip
// (i2c_slave_v2.c:183-190 runs only without the stretch cause).
void TestReadEndsAtNextEvent() {
	ResetStub();
	I2cAdapterESP adapter(I2C_NUM_0, 4, 5);
	StartSlave(adapter);

	I2cSlaveStubRaiseRequest();
	ExpectLog({"match:r"}, __LINE__);

	I2cSlaveStubRaiseReceive({0x01}, false);
	ExpectLog({"match:r", "stop:r", "end", "match:w", ReadEntry(0x01), "stop:w", "end"}, __LINE__);
}


// A probe is an address with no data. The driver reports nothing for it (on_receive needs bytes, i2c_slave_v2.c:122 and :171), so the
// adapter is not called and does not touch the hardware.
void TestProbeIsInvisible() {
	ResetStub();
	I2cAdapterESP adapter(I2C_NUM_0, 4, 5);
	StartSlave(adapter);

	I2cSlaveStubRaiseReceive({}, false);

	ExpectLog({}, __LINE__);
	ExpectCalls({}, __LINE__);
	I2C_TRUE(!i2cHardwareStub.stretched);
}


// A stop while a read is held releases the SCL: the FIFO is reset and the stretch cleared, so the master reads filler, the device is
// removed, and the held match is not served.
void TestStopDuringHeldReadReleasesStretch() {
	ResetStub();
	I2cAdapterESP adapter(I2C_NUM_0, 4, 5);
	StartSlave(adapter);
	matchPlan = {MatchAction::Hold};
	I2cSlaveStubRaiseRequest();
	ClearCalls();

	I2C_TRUE(adapter.SetSlaveListen(false) == ResultStatus::ok);

	ExpectCalls({"i2c_ll_txfifo_rst", "i2c_ll_slave_clear_stretch", "i2c_del_slave_device"}, __LINE__);
	I2C_TRUE(!i2cHardwareStub.stretched);
	I2C_TRUE(i2cHardwareStub.txFifo.empty());
	I2C_TRUE(fillCalls == 0);
	ExpectLog({"match:r"}, __LINE__);
}


// A stop from onSlaveWrite, during the fill: the device is kept, since the interrupt must not delete it, and the fill ends with an empty
// FIFO and the stretch released, so the master reads no bytes of a listen that is off. No onSlaveWrite runs after the stop: the stop is
// on the first call, so the fill makes one call.
void TestStopInsideFillKeepsDeviceAndEmptyFifo() {
	ResetStub();
	I2cAdapterESP adapter(I2C_NUM_0, 4, 5);
	StartSlave(adapter);
	stopOnFill = true;

	I2cSlaveStubRaiseRequest();

	I2C_TRUE(fillCalls == 1);
	I2C_TRUE(!CallsContain("i2c_del_slave_device"));
	I2C_TRUE(i2cHardwareStub.txFifo.empty());
	I2C_TRUE(!i2cHardwareStub.stretched);
	ExpectLog({"match:r"}, __LINE__);

	I2C_TRUE(adapter.Deinitialization() == ResultStatus::ok);
	I2C_TRUE(CallsContain("i2c_del_slave_device"));
}


// A stop while a write is deferred discards it with no Stop and no EndTransfer (ruling 34): the write's match was reported, and nothing
// after the stop is called.
void TestStopDuringHeldWriteDropsItSilently() {
	ResetStub();
	I2cAdapterESP adapter(I2C_NUM_0, 4, 5);
	StartSlave(adapter);
	matchPlan = {MatchAction::Hold};

	I2cSlaveStubRaiseReceive({0xF1}, false);
	I2C_TRUE(adapter.SetSlaveListen(false) == ResultStatus::ok);
	ExpectLog({"match:w"}, __LINE__);

	I2C_TRUE(adapter.ReleaseSlave() == ResultStatus::ok);
	ExpectLog({"match:w"}, __LINE__);
}


// A stop inside the write's own address match: the bytes are not delivered, and no Stop or EndTransfer follows (ruling 34).
void TestStopInsideWriteMatchDropsItSilently() {
	ResetStub();
	I2cAdapterESP adapter(I2C_NUM_0, 4, 5);
	StartSlave(adapter);
	matchPlan = {MatchAction::Stop};

	I2cSlaveStubRaiseReceive({0xF2, 0xF3}, false);

	ExpectLog({"match:w"}, __LINE__);
	I2C_TRUE(adapter.ReleaseSlave() == ResultStatus::ok);
	ExpectLog({"match:w"}, __LINE__);
}


// SetParameters is refused with busy while the listen is on, and while a hold is pending (ruling 36). The parameters change after the stop.
void TestSetParametersRefusedWhileListening() {
	ResetStub();
	I2cAdapterESP adapter(I2C_NUM_0, 4, 5);
	StartSlave(adapter);

	I2cAdapterESP::Parameters parameters;
	parameters.mode = I2cAdapterESP::Mode::Slave;
	parameters.slaveAddress = 0x43;
	I2C_TRUE(adapter.SetParameters(parameters) == ResultStatus::busy);

	matchPlan = {MatchAction::Hold};
	I2cSlaveStubRaiseRequest();
	I2C_TRUE(adapter.SetParameters(parameters) == ResultStatus::busy);
	ExpectLog({"match:r"}, __LINE__);

	I2C_TRUE(adapter.SetSlaveListen(false) == ResultStatus::ok);
	I2C_TRUE(adapter.SetParameters(parameters) == ResultStatus::ok);
}


// A stop from another task waits until the replay of the owner task has ended. The replay runs on a thread that is the owner, and its
// callback is held by the test. The stop yields while it waits, and the test releases the replay at the third yield. The replay then
// serves the held read, since the listen is still on, and the stop reports that read's end and deletes the device after it.
void TestStopFromOtherTaskWaitsForReplay() {
	ResetStub();
	I2cAdapterESP adapter(I2C_NUM_0, 4, 5);
	StartSlave(adapter);
	matchPlan = {MatchAction::Hold, MatchAction::BlockReplay};
	I2cSlaveStubRaiseRequest();
	ClearCalls();

	std::thread replayThread([&adapter]() {
		freertosCurrentTask = &replayOwnerTask;
		adapter.ReleaseSlave();
	});
	while (!replayInCallback) {
		std::this_thread::yield();
	}

	System::rtosDelayMsHandle = [](uint32) -> bool {
		sleepCalls++;
		if (sleepCalls == 3) {
			releaseReplay = true;
		}
		// The port sleeps here, so the replay's thread gets the section.
		std::this_thread::yield();
		return true;
	};
	freertosCurrentTask = &otherTask;
	I2C_TRUE(adapter.SetSlaveListen(false) == ResultStatus::ok);

	// If the stop did not wait, the replay is still held here, so it is released before the join.
	releaseReplay = true;
	replayThread.join();
	System::rtosDelayMsHandle = nullptr;
	freertosCurrentTask = nullptr;

	// The stop yields at least until the release at the third yield, and it may yield again while the replay finishes.
	I2C_TRUE(sleepCalls >= 3);
	ExpectLog({"match:r", "match:r", "stop:r", "end"}, __LINE__);
	I2C_TRUE(CallsContain("i2c_del_slave_device"));
}


// A stop from inside the replay's own callback does not wait for the replay, which is the same task, and the held read is released.
void TestStopFromOwnReplayDoesNotWait() {
	ResetStub();
	I2cAdapterESP adapter(I2C_NUM_0, 4, 5);
	StartSlave(adapter);
	matchPlan = {MatchAction::Hold, MatchAction::Stop};
	I2cSlaveStubRaiseRequest();
	ClearCalls();

	freertosCurrentTask = &replayOwnerTask;
	System::rtosDelayMsHandle = [](uint32) -> bool {
		sleepCalls++;
		return true;
	};
	I2C_TRUE(adapter.ReleaseSlave() == ResultStatus::ok);

	I2C_TRUE(sleepCalls == 0);
	ExpectLog({"match:r", "match:r"}, __LINE__);
	ExpectCalls({"i2c_ll_txfifo_rst", "i2c_ll_slave_clear_stretch"}, __LINE__);
	I2C_TRUE(!i2cHardwareStub.stretched);
	I2C_TRUE(!CallsContain("i2c_del_slave_device"));
	System::rtosDelayMsHandle = nullptr;
	freertosCurrentTask = nullptr;
}


// A read end that was served and not yet reported is reported by the stop, before it returns, once. A listen that starts again reports
// nothing more for that read.
void TestStopReportsPendingReadEnd() {
	ResetStub();
	I2cAdapterESP adapter(I2C_NUM_0, 4, 5);
	StartSlave(adapter);

	I2cSlaveStubRaiseRequest();
	ExpectLog({"match:r"}, __LINE__);
	ClearCalls();

	I2C_TRUE(adapter.SetSlaveListen(false) == ResultStatus::ok);
	ExpectLog({"match:r", "stop:r", "end"}, __LINE__);
	ExpectCalls({"i2c_del_slave_device"}, __LINE__);

	I2C_TRUE(adapter.SetSlaveListen(true) == ResultStatus::ok);
	I2cSlaveStubRaiseReceive({0x01}, false);
	ExpectLog({"match:r", "stop:r", "end", "match:w", ReadEntry(0x01), "stop:w", "end"}, __LINE__);
}


// An address match of a write (the driver calls on_request for it too) is not a read: the stretch is cleared, and nothing is filled or
// reported. The write's bytes come through on_receive.
void TestAddressMatchForWriteIsNotServedAsRead() {
	ResetStub();
	I2cAdapterESP adapter(I2C_NUM_0, 4, 5);
	StartSlave(adapter);

	I2cSlaveStubRaiseAddressMatch(false);

	ExpectCalls({"driver:on_request", "i2c_ll_slave_get_read_write_status", "i2c_ll_slave_clear_stretch"}, __LINE__);
	ExpectLog({}, __LINE__);
	I2C_TRUE(fillCalls == 0);
	I2C_TRUE(!i2cHardwareStub.stretched);
}


// A read request that arrives while ReleaseSlave is replaying (its interrupt runs inside the replayed callback) is served exactly once: the
// stretched read is the replayed one, so one fill and one clear.
void TestReadRaisedDuringReplayIsServedOnce() {
	ResetStub();
	I2cAdapterESP adapter(I2C_NUM_0, 4, 5);
	StartSlave(adapter);
	matchPlan = {MatchAction::Hold, MatchAction::RaiseRead};

	I2cSlaveStubRaiseRequest();
	ClearCalls();
	I2C_TRUE(adapter.ReleaseSlave() == ResultStatus::ok);

	// The raised read is the same stretched read the replay is serving: its match is the replayed one, so it is served once.
	ExpectLog({"match:r", "match:r"}, __LINE__);
	I2C_TRUE(CountCalls("i2c_ll_slave_clear_stretch") == 1);
	I2C_TRUE(fillCalls == fifoLength);
	I2C_TRUE(!i2cHardwareStub.stretched);
}


// A stop inside the address-match callback arms nothing: the read is not served, the stretch is released, and a later release does
// nothing. The device is removed by the adapter's next thread-side call, since the driver's interrupt must not delete it.
void TestStopInsideCallbackArmsNothing() {
	ResetStub();
	I2cAdapterESP adapter(I2C_NUM_0, 4, 5);
	StartSlave(adapter);
	matchPlan = {MatchAction::Stop};

	I2cSlaveStubRaiseRequest();

	ExpectLog({"match:r"}, __LINE__);
	ExpectCalls({"driver:on_request", "i2c_ll_slave_get_read_write_status", "i2c_ll_txfifo_rst", "i2c_ll_slave_clear_stretch"}, __LINE__);
	I2C_TRUE(fillCalls == 0);
	I2C_TRUE(!i2cHardwareStub.stretched);

	I2C_TRUE(adapter.ReleaseSlave() == ResultStatus::ok);
	ExpectLog({"match:r"}, __LINE__);

	ClearCalls();
	I2C_TRUE(adapter.Deinitialization() == ResultStatus::ok);
	ExpectCalls({"i2c_del_slave_device"}, __LINE__);
}


// The stop waits again when a replay of another task is claimed in the gap between its check and its decision. The sleep hook makes the
// claim. Its first call ends the first replay (its owner is another task) and starts a second one, whose callback holds until the second
// call. The stop sleeps while each replay runs, and decides only after the second replay has ended.
void TestStopWaitsAgainForReplayClaimedDuringWait() {
	ResetStub();
	I2cAdapterESP adapter(I2C_NUM_0, 4, 5);
	StartSlave(adapter);
	matchPlan = {MatchAction::Hold, MatchAction::BlockReplay, MatchAction::Hold, MatchAction::BlockReplay};
	I2cSlaveStubRaiseRequest();
	ClearCalls();

	firstReplayThread = std::thread([]() {
		freertosCurrentTask = &replayOwnerTask;
		slave->ReleaseSlave();
	});
	while (!replayInCallback) {
		std::this_thread::yield();
	}

	System::rtosDelayMsHandle = [](uint32) -> bool {
		sleepCalls++;
		if (sleepCalls == 1) {
			releaseReplay = true;
			firstReplayThread.join();
			replayInCallback = false;
			releaseReplay = false;
			I2cSlaveStubRaiseRequest();
			secondReplayThread = std::thread([]() {
				freertosCurrentTask = &secondOwnerTask;
				slave->ReleaseSlave();
			});
			while (!replayInCallback) {
				std::this_thread::yield();
			}
		}
		if (sleepCalls == 2) {
			releaseReplay = true;
		}
		std::this_thread::yield();
		return true;
	};
	freertosCurrentTask = &otherTask;
	I2C_TRUE(slave->SetSlaveListen(false) == ResultStatus::ok);

	releaseReplay = true;
	secondReplayThread.join();
	System::rtosDelayMsHandle = nullptr;
	freertosCurrentTask = nullptr;

	I2C_TRUE(sleepCalls >= 2);
	ExpectLog({"match:r", "match:r", "stop:r", "end", "match:r", "match:r", "stop:r", "end"}, __LINE__);
	I2C_TRUE(CallsContain("i2c_del_slave_device"));
}


void RunTest(void (*test)()) {
	test();
}


}


int main() {
	RunTest(TestReadFillsFifoAndClearsStretch);
	RunTest(TestTxFifoResetBeforeFill);
	RunTest(TestWriteCallbacks);
	RunTest(TestRepeatedStartWriteThenRead);
	RunTest(TestHoldWriteDefersDelivery);
	RunTest(TestReleaseDeliversWrite);
	RunTest(TestHeldWriteThenReadHoldsBoth);
	RunTest(TestSecondWriteWhileDeferredIsDropped);
	RunTest(TestOversizeHeldWriteIsDropped);
	RunTest(TestHeldWriteAtCapacityIsDelivered);
	RunTest(TestHoldReadKeepsStretch);
	RunTest(TestReleaseServesRead);
	RunTest(TestReadEndsAtNextEvent);
	RunTest(TestProbeIsInvisible);
	RunTest(TestStopDuringHeldReadReleasesStretch);
	RunTest(TestStopInsideFillKeepsDeviceAndEmptyFifo);
	RunTest(TestStopDuringHeldWriteDropsItSilently);
	RunTest(TestStopInsideWriteMatchDropsItSilently);
	RunTest(TestOversizeWriteThenRepeatedStartReadHasNoStop);
	RunTest(TestSetParametersRefusedWhileListening);
	RunTest(TestStopFromOtherTaskWaitsForReplay);
	RunTest(TestStopWaitsAgainForReplayClaimedDuringWait);
	RunTest(TestStopFromOwnReplayDoesNotWait);
	RunTest(TestStopReportsPendingReadEnd);
	RunTest(TestAddressMatchForWriteIsNotServedAsRead);
	RunTest(TestReadRaisedDuringReplayIsServedOnce);
	RunTest(TestStopInsideCallbackArmsNothing);

	if (failureCount != 0) {
		std::fprintf(stderr, "TestI2cSlave: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestI2cSlave: all checks passed\n");
	return 0;
}
