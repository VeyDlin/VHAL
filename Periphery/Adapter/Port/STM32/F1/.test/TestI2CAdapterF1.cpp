#include <VHAL.h>
#include <Stm32F1I2cSim.h>
#include <Adapter/Port/STM32/F1/I2CAdapterF1.h>
#include <chrono>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>


// Host tests for the F1 I2C master: the register sequence of the asynchronous read and write, the completion that ends the
// transfer, the error path, the IrqHandler dispatch, the scan range and the retry count of CheckDevice, and the ES096 workarounds
// (88 kHz standard mode, the misplaced-STOP reset, the analog-filter recovery). The register model is in shim/Stm32F1I2cSim.h. The
// test sets the status flags before each interrupt, so every step of the sequence is fixed. The checks never wait on a flag that
// the model does not raise, so a failing build reports a failure and does not hang.


namespace {


int failureCount = 0;

I2C_TypeDef regs;
std::vector<I2CAdapterF1::Error> errors;
int completeCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestI2CAdapterF1.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestI2CAdapterF1.cpp:%d: check failed: %s (actual %llu, expected %llu)\n", line, expression, actual, expected);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)
#define EXPECT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual " == " #expected, __LINE__)


void ResetCase() {
	SimResetModel();
	regs.CR1 = 0;
	regs.CR2 = 0;
	regs.SR1.suppressed = 0;
	regs.SR2.suppressed = 0;
	regs.SR1 = 0;
	regs.SR2 = 0;
	errors.clear();
	completeCount = 0;
	simResetCount = 0;
}


void SetFlags(uint32 sr1) {
	regs.SR1 = sr1;
}


uint32 LastWritten() {
	return simWritten.empty() ? 0xFFFFFFFF : simWritten.back();
}


bool AckEnabled() {
	return (regs.CR1 & I2C_CR1_ACK) != 0;
}


bool ItBufEnabled() {
	return (regs.CR2 & I2C_CR2_ITBUFEN) != 0;
}


void WireCallbacks(I2CAdapterF1 &adapter) {
	adapter.onComplete = []() {
		completeCount++;
	};
	adapter.onError = [](I2CAdapterF1::Error error) {
		errors.push_back(error);
	};
}


// A GPIO stand-in with the calls the recovery makes. It appends each level it is driven to on busLog, as "C1 " for SCL high
// and "D0 " for SDA low. With stuckLow set, the line reads low whatever is driven, as a slave holding SDA low does.
std::string busLog;


struct FakeGpio {
	enum class Mode { Input, OpenDrain, AlternateOpenDrain };
	enum class Pull { None, Up, Down };
	enum class Speed { Low, Medium, High, VeryHigh };

	struct Parameters {
		Mode mode = Mode::Input;
		Pull pull = Pull::None;
		Speed speed = Speed::Medium;
	};

	char name = '?';
	bool level = true;
	bool stuckLow = false;
	Parameters parameters;

	ResultStatus SetParameters(Parameters value) {
		parameters = value;
		return ResultStatus::ok;
	}

	void SetState(bool state) {
		busLog += name;
		busLog += state ? "1 " : "0 ";
		if (!stuckLow) {
			level = state;
		}
	}

	bool GetState() {
		return stuckLow ? false : level;
	}
};


// ES096 2.8.5: standard mode is limited to 88 kHz, so the 100 kHz request runs at 88 kHz. Fast mode keeps its clock.
void TestClockSpeedIsInHertz() {
	ResetCase();
	I2CAdapterF1 adapter(&regs, 36000000);

	I2CAdapterF1::Parameters params;
	params.speed = I2CAdapterF1::Speed::Standard;
	EXPECT(adapter.SetParameters(params) == ResultStatus::ok);
	EXPECT_EQ(simInitClockSpeed, 88000);

	params.speed = I2CAdapterF1::Speed::Fast;
	EXPECT(adapter.SetParameters(params) == ResultStatus::ok);
	EXPECT_EQ(simInitClockSpeed, 400000);
}


void ReadPreamble(I2CAdapterF1 &adapter, uint8 out[], uint32 size) {
	EXPECT(adapter.ReadByteArrayAsync(0x50, 0x10, 1, out, size) == ResultStatus::ok);

	SetFlags(I2C_SR1_SB);
	adapter.IrqEventHandler();
	EXPECT_EQ(LastWritten(), 0xA0);

	SetFlags(I2C_SR1_ADDR);
	adapter.IrqEventHandler();

	SetFlags(I2C_SR1_TXE);
	adapter.IrqEventHandler();
	EXPECT_EQ(LastWritten(), 0x10);

	SetFlags(I2C_SR1_BTF);
	adapter.IrqEventHandler();
	EXPECT_EQ(simStartCount, 2);

	SetFlags(I2C_SR1_SB);
	adapter.IrqEventHandler();
	EXPECT_EQ(LastWritten(), 0xA1);
}


void TestAsyncReadWithRegisterThreeBytes() {
	ResetCase();
	I2CAdapterF1 adapter(&regs, 36000000);
	WireCallbacks(adapter);
	simRxQueue = { 0x11, 0x22, 0x33 };
	uint8 out[3] = { 0, 0, 0 };

	ReadPreamble(adapter, out, 3);
	EXPECT(regs.CR1 & I2C_CR1_PE);
	EXPECT(adapter.ReadByteArrayAsync(0x50, 0x10, 1, out, 3) == ResultStatus::busy);

	SetFlags(I2C_SR1_ADDR);
	adapter.IrqEventHandler();
	EXPECT(AckEnabled());
	EXPECT_EQ(simWritten.size(), 3);

	SetFlags(I2C_SR1_BTF);
	adapter.IrqEventHandler();
	EXPECT(!AckEnabled());
	EXPECT_EQ(out[0], 0x11);

	SetFlags(I2C_SR1_BTF);
	adapter.IrqEventHandler();
	EXPECT_EQ(simStopCount, 1);
	EXPECT_EQ(out[1], 0x22);
	EXPECT_EQ(out[2], 0x33);
	EXPECT_EQ(completeCount, 1);

	if (completeCount == 1) {
		EXPECT(adapter.Await() == ResultStatus::ok);
	}
	EXPECT(adapter.ReadByteArrayAsync(0x50, 0x10, 1, out, 3) == ResultStatus::ok);
}


void TestAsyncReadOneByte() {
	ResetCase();
	I2CAdapterF1 adapter(&regs, 36000000);
	WireCallbacks(adapter);
	simRxQueue = { 0x5A };
	uint8 out[1] = { 0 };

	ReadPreamble(adapter, out, 1);

	SetFlags(I2C_SR1_ADDR);
	adapter.IrqEventHandler();
	EXPECT(!AckEnabled());
	EXPECT_EQ(simStopCount, 1);
	EXPECT(ItBufEnabled());

	SetFlags(I2C_SR1_RXNE);
	adapter.IrqEventHandler();
	EXPECT_EQ(out[0], 0x5A);
	EXPECT_EQ(completeCount, 1);
}


void TestAsyncReadTwoBytes() {
	ResetCase();
	I2CAdapterF1 adapter(&regs, 36000000);
	WireCallbacks(adapter);
	simRxQueue = { 0x0A, 0x0B };
	uint8 out[2] = { 0, 0 };

	ReadPreamble(adapter, out, 2);

	SetFlags(I2C_SR1_ADDR);
	adapter.IrqEventHandler();
	EXPECT(!AckEnabled());
	EXPECT(regs.CR1 & I2C_CR1_POS);
	EXPECT(!ItBufEnabled());

	SetFlags(I2C_SR1_BTF);
	adapter.IrqEventHandler();
	EXPECT_EQ(simStopCount, 1);
	EXPECT_EQ(out[0], 0x0A);
	EXPECT_EQ(out[1], 0x0B);
	EXPECT_EQ(completeCount, 1);
}


void TestAsyncReadFiveBytes() {
	ResetCase();
	I2CAdapterF1 adapter(&regs, 36000000);
	WireCallbacks(adapter);
	simRxQueue = { 1, 2, 3, 4, 5 };
	uint8 out[5] = { 0, 0, 0, 0, 0 };

	ReadPreamble(adapter, out, 5);

	SetFlags(I2C_SR1_ADDR);
	adapter.IrqEventHandler();
	EXPECT(ItBufEnabled());

	SetFlags(I2C_SR1_RXNE);
	adapter.IrqEventHandler();
	EXPECT_EQ(out[0], 1);

	SetFlags(I2C_SR1_RXNE);
	adapter.IrqEventHandler();
	EXPECT_EQ(out[1], 2);
	EXPECT(!ItBufEnabled());

	SetFlags(I2C_SR1_BTF);
	adapter.IrqEventHandler();
	EXPECT(!AckEnabled());
	EXPECT_EQ(out[2], 3);

	SetFlags(I2C_SR1_BTF);
	adapter.IrqEventHandler();
	EXPECT_EQ(simStopCount, 1);
	EXPECT_EQ(out[3], 4);
	EXPECT_EQ(out[4], 5);
	EXPECT_EQ(completeCount, 1);
}


void TestAsyncWriteRegisterThenData() {
	ResetCase();
	I2CAdapterF1 adapter(&regs, 36000000);
	WireCallbacks(adapter);
	uint8 data[2] = { 0xD0, 0xD1 };

	EXPECT(adapter.WriteByteArrayAsync(0x50, 0x0102, 2, data, 2) == ResultStatus::ok);
	EXPECT(regs.CR1 & I2C_CR1_PE);

	SetFlags(I2C_SR1_SB);
	adapter.IrqEventHandler();
	EXPECT_EQ(LastWritten(), 0xA0);

	SetFlags(I2C_SR1_ADDR);
	adapter.IrqEventHandler();
	EXPECT_EQ(simWritten.size(), 1);

	SetFlags(I2C_SR1_TXE);
	adapter.IrqEventHandler();
	EXPECT_EQ(LastWritten(), 0x01);

	SetFlags(I2C_SR1_TXE);
	adapter.IrqEventHandler();
	EXPECT_EQ(LastWritten(), 0x02);

	SetFlags(I2C_SR1_TXE);
	adapter.IrqEventHandler();
	EXPECT_EQ(LastWritten(), 0xD0);

	SetFlags(I2C_SR1_TXE);
	adapter.IrqEventHandler();
	EXPECT_EQ(LastWritten(), 0xD1);
	EXPECT(!ItBufEnabled());

	SetFlags(I2C_SR1_BTF);
	adapter.IrqEventHandler();
	EXPECT_EQ(simStopCount, 1);
	EXPECT_EQ(completeCount, 1);
	EXPECT_EQ(simWritten.size(), 5);

	if (completeCount == 1) {
		EXPECT(adapter.Await() == ResultStatus::ok);
	}
	EXPECT(adapter.WriteByteArrayAsync(0x50, 0x10, 1, data, 1) == ResultStatus::ok);
}


void TestAsyncWriteRegisterOnly() {
	ResetCase();
	I2CAdapterF1 adapter(&regs, 36000000);
	WireCallbacks(adapter);
	uint8 unused[1] = { 0 };

	EXPECT(adapter.WriteByteArrayAsync(0x50, 0x33, 1, unused, 0) == ResultStatus::ok);

	SetFlags(I2C_SR1_SB);
	adapter.IrqEventHandler();
	SetFlags(I2C_SR1_ADDR);
	adapter.IrqEventHandler();
	SetFlags(I2C_SR1_TXE);
	adapter.IrqEventHandler();
	EXPECT_EQ(LastWritten(), 0x33);
	EXPECT(!ItBufEnabled());

	SetFlags(I2C_SR1_BTF);
	adapter.IrqEventHandler();
	EXPECT_EQ(simStopCount, 1);
	EXPECT_EQ(completeCount, 1);
}


void TestAcknowledgeFailureEndsTransfer() {
	ResetCase();
	I2CAdapterF1 adapter(&regs, 36000000);
	WireCallbacks(adapter);
	uint8 data[1] = { 0x01 };

	EXPECT(adapter.WriteByteArrayAsync(0x50, 0x10, 1, data, 1) == ResultStatus::ok);
	SetFlags(I2C_SR1_SB);
	adapter.IrqEventHandler();

	SetFlags(I2C_SR1_AF);
	adapter.IrqErrorHandler();

	EXPECT_EQ(errors.size(), 1);
	if (!errors.empty()) {
		EXPECT(errors[0] == I2CAdapterF1::Error::AcknowledgeFailure);
		EXPECT(!(regs.SR1 & I2C_SR1_AF));
		EXPECT_EQ(simStopCount, 1);
		EXPECT(!(regs.CR2 & I2C_CR2_ITEVTEN));
		EXPECT(adapter.Await() == ResultStatus::error);
	}
	EXPECT(adapter.WriteByteArrayAsync(0x50, 0x10, 1, data, 1) == ResultStatus::ok);
}


// Each error flag is reported when its interrupt is enabled, and the flag is cleared. A misplaced START or STOP (BERR) is an error
// on the F1 too: ES096 has no spurious bus error item, so it is reported and the transfer ends.
void TestErrorFlagsAreReported() {
	struct Case {
		uint32 flag;
		I2CAdapterF1::Error expected;
	};
	const Case cases[] = {
		{ I2C_SR1_BERR, I2CAdapterF1::Error::MisplacedStartStop },
		{ I2C_SR1_ARLO, I2CAdapterF1::Error::ArbitrationLost },
		{ I2C_SR1_OVR, I2CAdapterF1::Error::OverUnderRun },
	};

	for (const Case &item : cases) {
		ResetCase();
		I2CAdapterF1 adapter(&regs, 36000000);
		WireCallbacks(adapter);
		uint8 data[1] = { 0x01 };

		EXPECT(adapter.ReadByteArrayAsync(0x50, 0x10, 1, data, 1) == ResultStatus::ok);
		SetFlags(item.flag);
		adapter.IrqErrorHandler();

		EXPECT_EQ(errors.size(), 1);
		if (!errors.empty()) {
			EXPECT(errors[0] == item.expected);
		}
		EXPECT(!(regs.SR1 & item.flag));
		EXPECT(!(regs.CR2 & I2C_CR2_ITERREN));
	}
}


void TestIrqHandlerDispatchesEventsAndErrors() {
	ResetCase();
	I2CAdapterF1 adapter(&regs, 36000000);
	WireCallbacks(adapter);
	uint8 data[1] = { 0x01 };

	EXPECT(adapter.WriteByteArrayAsync(0x50, 0x10, 1, data, 1) == ResultStatus::ok);

	SetFlags(I2C_SR1_SB);
	adapter.IrqHandler();
	EXPECT_EQ(LastWritten(), 0xA0);
	EXPECT_EQ(errors.size(), 0);

	SetFlags(I2C_SR1_AF);
	adapter.IrqHandler();
	EXPECT_EQ(errors.size(), 1);
	if (!errors.empty()) {
		EXPECT(errors[0] == I2CAdapterF1::Error::AcknowledgeFailure);
	}
}


void TestReadWithZeroSizeIsRejected() {
	ResetCase();
	I2CAdapterF1 adapter(&regs, 36000000);
	uint8 out[1] = { 0 };

	EXPECT(adapter.ReadByteArrayAsync(0x50, 0x10, 1, out, 0) == ResultStatus::invalidParameter);
	EXPECT_EQ(simStartCount, 0);
	EXPECT(adapter.WriteByteArrayAsync(0x50, 0x10, 1, out, 1) == ResultStatus::ok);
}


void TestScanFindsOnlyUserAddresses() {
	ResetCase();
	I2CAdapterF1 adapter(&regs, 36000000);
	simAutoAck = true;
	simAckDevices = { 0x03, 0x3C, 0x50, 0x78 };
	uint8 list[8] = { 0 };

	Result<uint8> result = adapter.Scan(list, 8);
	EXPECT(result.IsOk());
	EXPECT_EQ(result.Value(), 2);
	EXPECT_EQ(list[0], 0x3C);
	EXPECT_EQ(list[1], 0x50);
}


void TestScanStopsWhenListIsFull() {
	ResetCase();
	I2CAdapterF1 adapter(&regs, 36000000);
	simAutoAck = true;
	simAckDevices = { 0x10, 0x11, 0x12 };
	uint8 list[2] = { 0 };

	Result<uint8> result = adapter.Scan(list, 2);
	EXPECT(result.IsOk());
	EXPECT_EQ(result.Value(), 2);
	EXPECT_EQ(list[0], 0x10);
	EXPECT_EQ(list[1], 0x11);
}


// The bus never frees, so the wait for it runs out its timeout and CheckDevice reports busy without starting a transfer.
void TestCheckDeviceTimesOutWhileBusStaysBusy() {
	ResetCase();
	I2CAdapterF1 adapter(&regs, 36000000);
	adapter.SetTimeout(20);
	regs.SR2 = I2C_SR2_BUSY;

	uint64 begin = System::GetTick();
	EXPECT(adapter.CheckDevice(0x55, 1) == ResultStatus::busy);
	EXPECT(System::GetTick() - begin >= 20);
	EXPECT_EQ(simStartCount, 0);
}



// The device acknowledges neither ADDR nor AF, so the wait for the address flags runs out its timeout. The attempt then ends
// as a missing device, with the STOP sent.
void TestCheckDeviceAddressWaitTimesOut() {
	ResetCase();
	simAutoAck = true;
	simAckDevices = { 0x55 };
	regs.SR1.suppressed = I2C_SR1_ADDR | I2C_SR1_AF;
	I2CAdapterF1 adapter(&regs, 36000000);
	adapter.SetTimeout(20);

	uint64 begin = System::GetTick();
	EXPECT(adapter.CheckDevice(0x55, 1) == ResultStatus::error);
	EXPECT(System::GetTick() - begin >= 20);
}


// The device acknowledges, and the bus stays busy after the STOP, so the wait for the bus to go idle runs out its timeout.
void TestCheckDeviceBusyAfterAcknowledgeTimesOut() {
	ResetCase();
	simAutoAck = true;
	simAckDevices = { 0x55 };
	simStopLeavesBusy = true;
	I2CAdapterF1 adapter(&regs, 36000000);
	adapter.SetTimeout(20);

	uint64 begin = System::GetTick();
	EXPECT(adapter.CheckDevice(0x55, 1) == ResultStatus::busy);
	EXPECT(System::GetTick() - begin >= 20);
}


// The device does not acknowledge, and the bus stays busy after the STOP that ends the attempt, so the wait for the bus to go
// idle runs out its timeout.
void TestCheckDeviceBusyAfterNoAcknowledgeTimesOut() {
	ResetCase();
	simAutoAck = true;
	simStopLeavesBusy = true;
	I2CAdapterF1 adapter(&regs, 36000000);
	adapter.SetTimeout(20);

	uint64 begin = System::GetTick();
	EXPECT(adapter.CheckDevice(0x55, 1) == ResultStatus::busy);
	EXPECT(System::GetTick() - begin >= 20);
}


// The start condition never sets SB, so the wait for SB runs out its timeout and the attempt ends with error.
void TestCheckDeviceStartWaitTimesOut() {
	ResetCase();
	I2CAdapterF1 adapter(&regs, 36000000);
	adapter.SetTimeout(20);

	uint64 begin = System::GetTick();
	EXPECT(adapter.CheckDevice(0x55, 1) == ResultStatus::error);
	EXPECT(System::GetTick() - begin >= 20);
	EXPECT_EQ(simStartCount, 1);
}


// The address flags never rise on a blocking write, so the wait for them runs out its timeout and the write gives up.
void TestWriteAddressWaitTimesOut() {
	ResetCase();
	simAutoAck = true;
	simAckDevices = { 0x55 };
	regs.SR1.suppressed = I2C_SR1_ADDR | I2C_SR1_AF;
	I2CAdapterF1 adapter(&regs, 36000000);
	adapter.SetTimeout(20);
	uint8 data[1] = { 0x33 };

	uint64 begin = System::GetTick();
	EXPECT(adapter.WriteByteArray(0x55, 0x10, 1, data, 1) == ResultStatus::timeout);
	EXPECT(System::GetTick() - begin >= 20);
}


// The address is acknowledged but the transmit register never empties, so the wait before the memory address byte runs out.
void TestWriteTransmitEmptyWaitTimesOut() {
	ResetCase();
	simAutoAck = true;
	simAckDevices = { 0x55 };
	regs.SR1.suppressed = I2C_SR1_TXE;
	I2CAdapterF1 adapter(&regs, 36000000);
	adapter.SetTimeout(20);
	uint8 data[1] = { 0x33 };

	uint64 begin = System::GetTick();
	EXPECT(adapter.WriteByteArray(0x55, 0x10, 1, data, 1) == ResultStatus::timeout);
	EXPECT(System::GetTick() - begin >= 20);
}


// A data byte is sent and BTF stays set after it, so the wait for BTF to clear runs out its timeout. The write still completes,
// because the wait after the last byte finds BTF set.
void TestWriteByteTransferWaitTimesOut() {
	ResetCase();
	simAutoAck = true;
	simAckDevices = { 0x55 };
	I2CAdapterF1 adapter(&regs, 36000000);
	adapter.SetTimeout(20);
	uint8 data[1] = { 0x33 };

	uint64 begin = System::GetTick();
	EXPECT(adapter.WriteByteArray(0x55, 0x10, 1, data, 1) == ResultStatus::ok);
	EXPECT(System::GetTick() - begin >= 20);
}


// BTF never sets after the data, so the wait after the last byte runs out its timeout and the write gives up with error.
void TestWriteEndWaitTimesOut() {
	ResetCase();
	simAutoAck = true;
	simAckDevices = { 0x55 };
	regs.SR1.suppressed = I2C_SR1_BTF;
	I2CAdapterF1 adapter(&regs, 36000000);
	adapter.SetTimeout(20);
	uint8 data[1] = { 0x33 };

	uint64 begin = System::GetTick();
	EXPECT(adapter.WriteByteArray(0x55, 0x10, 1, data, 1) == ResultStatus::error);
	EXPECT(System::GetTick() - begin >= 20);
}


// The read address is acknowledged but no byte comes back, so the wait for the receive register runs out its timeout.
void TestReadReceiveWaitTimesOut() {
	ResetCase();
	simAutoAck = true;
	simAckDevices = { 0x55 };
	I2CAdapterF1 adapter(&regs, 36000000);
	adapter.SetTimeout(20);
	uint8 data[1] = { 0 };

	uint64 begin = System::GetTick();
	EXPECT(adapter.ReadByteArray(0x55, 0x10, 1, data, 1) == ResultStatus::error);
	EXPECT(System::GetTick() - begin >= 20);
}


// Two bytes are read, and BTF stays clear after the read address, so the wait for BTF runs out its timeout and the read gives up.
void TestReadTwoBytesBtfWaitTimesOut() {
	ResetCase();
	simAutoAck = true;
	simAckDevices = { 0x55 };
	I2CAdapterF1 adapter(&regs, 36000000);
	adapter.SetTimeout(20);
	uint8 data[2] = { 0, 0 };

	uint64 begin = System::GetTick();
	EXPECT(adapter.ReadByteArray(0x55, 0x10, 1, data, 2) == ResultStatus::error);
	EXPECT(System::GetTick() - begin >= 20);
}


void TestCheckDeviceRetriesRepeatCount() {
	ResetCase();
	I2CAdapterF1 adapter(&regs, 36000000);
	simAutoAck = true;

	EXPECT(adapter.CheckDevice(0x55, 3) == ResultStatus::error);
	EXPECT_EQ(simStartCount, 3);
}



// The interrupt handlers run on another thread, as they do on the device. Await must last until the transfer ends.
void TestAwaitWaitsForWorkerThread() {
	ResetCase();
	I2CAdapterF1 adapter(&regs, 36000000);
	WireCallbacks(adapter);
	uint8 data[1] = { 0x01 };

	EXPECT(adapter.WriteByteArrayAsync(0x50, 0x10, 1, data, 1) == ResultStatus::ok);

	std::thread worker([&adapter]() {
		std::this_thread::sleep_for(std::chrono::milliseconds(50));
		SetFlags(I2C_SR1_SB);
		adapter.IrqEventHandler();
		SetFlags(I2C_SR1_ADDR);
		adapter.IrqEventHandler();
		SetFlags(I2C_SR1_TXE);
		adapter.IrqEventHandler();
		SetFlags(I2C_SR1_TXE);
		adapter.IrqEventHandler();
		SetFlags(I2C_SR1_BTF);
		adapter.IrqEventHandler();
	});

	std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
	ResultStatus awaitStatus = adapter.Await();
	std::chrono::milliseconds elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start);
	worker.join();

	EXPECT(awaitStatus == ResultStatus::ok);
	EXPECT(elapsed.count() >= 40);
	EXPECT_EQ(completeCount, 1);
}



// A blocking read with a one-byte register: the register is written, then a repeated START sends the read address.
void TestBlockingReadWithOneByteRegister() {
	ResetCase();
	I2CAdapterF1 adapter(&regs, 36000000);
	simAutoAck = true;
	simAckDevices = { 0x50 };
	simRxQueue = { 0x5A };
	uint8 out[1] = { 0 };

	EXPECT(adapter.ReadByteArray(0x50, 0x10, 1, out, 1) == ResultStatus::ok);
	EXPECT_EQ(simStartCount, 2);
	EXPECT(simWritten == std::vector<uint32>({ 0xA0, 0x10, 0xA1 }));
	EXPECT_EQ(out[0], 0x5A);
}



void TestBlockingReadWithTwoByteRegister() {
	ResetCase();
	I2CAdapterF1 adapter(&regs, 36000000);
	simAutoAck = true;
	simAckDevices = { 0x50 };
	simRxQueue = { 0x5A };
	uint8 out[1] = { 0 };

	EXPECT(adapter.ReadByteArray(0x50, 0x0102, 2, out, 1) == ResultStatus::ok);
	EXPECT_EQ(simStartCount, 2);
	EXPECT(simWritten == std::vector<uint32>({ 0xA0, 0x01, 0x02, 0xA1 }));
	EXPECT_EQ(out[0], 0x5A);
}



void TestBlockingAddressSizeMustBeOneOrTwo() {
	ResetCase();
	I2CAdapterF1 adapter(&regs, 36000000);
	uint8 buffer[1] = { 0x01 };

	EXPECT(adapter.ReadByteArray(0x50, 0x10, 0, buffer, 1) == ResultStatus::invalidParameter);
	EXPECT(adapter.WriteByteArray(0x50, 0x10, 0, buffer, 1) == ResultStatus::invalidParameter);
	EXPECT(adapter.ReadByteArray(0x50, 0x10, 3, buffer, 1) == ResultStatus::invalidParameter);
	EXPECT(adapter.WriteByteArray(0x50, 0x10, 3, buffer, 1) == ResultStatus::invalidParameter);
	EXPECT_EQ(simStartCount, 0);
}



// ES096 2.8.4: ResetPeripheral() pulses the software reset and programs the parameters again. It refuses while a transfer runs,
// and then no reset is sent.
void TestResetPeripheralPulsesResetAndReprograms() {
	ResetCase();
	I2CAdapterF1 adapter(&regs, 36000000);
	I2CAdapterF1::Parameters params;
	params.speed = I2CAdapterF1::Speed::Fast;
	EXPECT(adapter.SetParameters(params) == ResultStatus::ok);
	simInitClockSpeed = 0;

	EXPECT(adapter.ResetPeripheral() == ResultStatus::ok);
	EXPECT_EQ(simResetCount, 1);
	EXPECT((regs.CR1 & I2C_CR1_SWRST) == 0);
	EXPECT_EQ(simInitClockSpeed, 400000);

	uint8 data[1] = { 0x01 };
	EXPECT(adapter.ReadByteArrayAsync(0x50, 0x10, 1, data, 1) == ResultStatus::ok);
	EXPECT(adapter.ResetPeripheral() == ResultStatus::busy);
	EXPECT_EQ(simResetCount, 1);
}


// Overrun, misplaced START or STOP, and arbitration loss. The first two hold the bus until STOP is sent. Arbitration loss
// releases the bus by itself.
void TestBusErrorsSendStopExceptArbitration() {
	struct Case {
		uint32 flag;
		I2CAdapterF1::Error expected;
		uint32 expectedStops;
	};
	const Case cases[] = {
		{ I2C_SR1_BERR, I2CAdapterF1::Error::MisplacedStartStop, 1 },
		{ I2C_SR1_OVR, I2CAdapterF1::Error::OverUnderRun, 1 },
		{ I2C_SR1_ARLO, I2CAdapterF1::Error::ArbitrationLost, 0 },
	};

	for (const Case &item : cases) {
		ResetCase();
		I2CAdapterF1 adapter(&regs, 36000000);
		WireCallbacks(adapter);
		uint8 data[1] = { 0x01 };

		EXPECT(adapter.ReadByteArrayAsync(0x50, 0x10, 1, data, 1) == ResultStatus::ok);
		SetFlags(item.flag);
		adapter.IrqErrorHandler();

		EXPECT_EQ(simStopCount, item.expectedStops);
		EXPECT_EQ(errors.size(), 1);
		if (!errors.empty()) {
			EXPECT(errors[0] == item.expected);
		}
		EXPECT(adapter.Await() == ResultStatus::error);
	}
}



void TestSetParametersRefusedWhileTransferRuns() {
	ResetCase();
	I2CAdapterF1 adapter(&regs, 36000000);
	uint8 data[1] = { 0x01 };

	EXPECT(adapter.WriteByteArrayAsync(0x50, 0x10, 1, data, 1) == ResultStatus::ok);

	I2CAdapterF1::Parameters params;
	params.speed = I2CAdapterF1::Speed::Fast;
	EXPECT(adapter.SetParameters(params) == ResultStatus::busy);
	EXPECT_EQ(simInitClockSpeed, 0);
}



// An asynchronous read with no register address starts at once: START, device address for read, then the data.
void TestAsyncReadWithoutRegisterStartsAtOnce() {
	ResetCase();
	I2CAdapterF1 adapter(&regs, 36000000);
	WireCallbacks(adapter);
	simRxQueue = { 0x7E };
	uint8 out[1] = { 0 };

	EXPECT(adapter.ReadByteArrayAsync(0x50, 0x00, 0, out, 1) == ResultStatus::ok);

	SetFlags(I2C_SR1_SB);
	adapter.IrqEventHandler();
	EXPECT_EQ(LastWritten(), 0xA1);

	SetFlags(I2C_SR1_ADDR);
	adapter.IrqEventHandler();
	EXPECT_EQ(simStopCount, 1);

	SetFlags(I2C_SR1_RXNE);
	adapter.IrqEventHandler();
	EXPECT_EQ(out[0], 0x7E);
	EXPECT_EQ(completeCount, 1);
}



// FastPlus is refused before anything is set up, so the user's hooks do not run.
void TestFastPlusIsRefusedBeforeHooks() {
	ResetCase();
	I2CAdapterF1 adapter(&regs, 36000000);
	int hookCalls = 0;
	adapter.beforePeripheryInitialization = [&hookCalls]() {
		hookCalls++;
		return ResultStatus::ok;
	};
	adapter.afterPeripheryInitialization = [&hookCalls]() {
		hookCalls++;
		return ResultStatus::ok;
	};

	I2CAdapterF1::Parameters params;
	params.speed = I2CAdapterF1::Speed::FastPlus;
	EXPECT(adapter.SetParameters(params) == ResultStatus::notSupported);
	EXPECT_EQ(hookCalls, 0);
	EXPECT_EQ(simInitClockSpeed, 0);
}



// ES096 2.8.7: a bus whose lines can be driven recovers. The levels are driven in the order of the errata, the reset pulse is sent,
// the pins go back to alternate open drain and the peripheral is enabled.
void TestRecoverBusDrivesTheErrataSequence() {
	ResetCase();
	I2CAdapterF1 adapter(&regs, 36000000);
	busLog.clear();

	FakeGpio scl;
	scl.name = 'C';
	FakeGpio sda;
	sda.name = 'D';
	LL_I2C_Enable(&regs);

	EXPECT(adapter.RecoverBus(scl, sda) == ResultStatus::ok);
	EXPECT(busLog == "C1 D1 D0 C0 C1 D1 ");
	EXPECT(scl.parameters.mode == FakeGpio::Mode::AlternateOpenDrain);
	EXPECT(sda.parameters.mode == FakeGpio::Mode::AlternateOpenDrain);
	EXPECT_EQ(simResetCount, 1);
	EXPECT((regs.CR1 & I2C_CR1_SWRST) == 0);
	EXPECT(LL_I2C_IsEnabled(&regs) != 0);
}


// A line held low by a slave cannot be driven high, so the check after SDA is raised fails. The recovery reports an error and
// leaves the peripheral disabled, with no reset pulse.
void TestRecoverBusReportsAStuckLine() {
	ResetCase();
	I2CAdapterF1 adapter(&regs, 36000000);
	busLog.clear();

	FakeGpio scl;
	scl.name = 'C';
	FakeGpio sda;
	sda.name = 'D';
	sda.stuckLow = true;
	LL_I2C_Enable(&regs);

	EXPECT(adapter.RecoverBus(scl, sda) == ResultStatus::error);
	EXPECT(busLog == "C1 D1 ");
	EXPECT(LL_I2C_IsEnabled(&regs) == 0);
	EXPECT_EQ(simResetCount, 0);
}



// The bus never frees, and the clock starts 16 ms short of 2^32, so the 40 ms timeout ends after the 32-bit wrap. The wait runs its
// full 40 ms across the wrap: the clock has passed 2^32 when CheckDevice returns busy, and no transfer started.
void TestBusyWaitTimesOutAcrossThirtyTwoBitWrap() {
	ResetCase();
	simManualTick = true;
	System::tickLow = 0xFFFFFFF0u;
	simTickHigh = 0;
	I2CAdapterF1 adapter(&regs, 36000000);
	adapter.SetTimeout(40);
	regs.SR2 = I2C_SR2_BUSY;

	const uint64 begin = System::GetMs();
	EXPECT(adapter.CheckDevice(0x55, 1) == ResultStatus::busy);
	EXPECT(System::GetMs() - begin >= 40);
	EXPECT(System::GetMs() >= (static_cast<uint64>(1) << 32));
	EXPECT_EQ(simStartCount, 0);
}


}


int main() {
	TestClockSpeedIsInHertz();
	TestBusyWaitTimesOutAcrossThirtyTwoBitWrap();
	TestCheckDeviceTimesOutWhileBusStaysBusy();
	TestCheckDeviceAddressWaitTimesOut();
	TestCheckDeviceBusyAfterAcknowledgeTimesOut();
	TestCheckDeviceBusyAfterNoAcknowledgeTimesOut();
	TestCheckDeviceStartWaitTimesOut();
	TestWriteAddressWaitTimesOut();
	TestWriteTransmitEmptyWaitTimesOut();
	TestWriteByteTransferWaitTimesOut();
	TestWriteEndWaitTimesOut();
	TestReadReceiveWaitTimesOut();
	TestReadTwoBytesBtfWaitTimesOut();
	TestAsyncReadWithRegisterThreeBytes();
	TestAsyncReadOneByte();
	TestAsyncReadTwoBytes();
	TestAsyncReadFiveBytes();
	TestAsyncWriteRegisterThenData();
	TestAsyncWriteRegisterOnly();
	TestAcknowledgeFailureEndsTransfer();
	TestErrorFlagsAreReported();
	TestIrqHandlerDispatchesEventsAndErrors();
	TestReadWithZeroSizeIsRejected();
	TestScanFindsOnlyUserAddresses();
	TestScanStopsWhenListIsFull();
	TestCheckDeviceRetriesRepeatCount();
	TestAwaitWaitsForWorkerThread();
	TestBlockingReadWithOneByteRegister();
	TestBlockingReadWithTwoByteRegister();
	TestBlockingAddressSizeMustBeOneOrTwo();
	TestBusErrorsSendStopExceptArbitration();
	TestSetParametersRefusedWhileTransferRuns();
	TestFastPlusIsRefusedBeforeHooks();
	TestAsyncReadWithoutRegisterStartsAtOnce();
	TestResetPeripheralPulsesResetAndReprograms();
	TestRecoverBusDrivesTheErrataSequence();
	TestRecoverBusReportsAStuckLine();

	if (failureCount != 0) {
		std::fprintf(stderr, "%d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("all I2C F1 checks passed\n");
	return 0;
}
