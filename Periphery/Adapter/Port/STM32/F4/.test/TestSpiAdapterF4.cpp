#include <VHAL.h>
#include <Stm32F4SpiSim.h>
#include <Adapter/Port/STM32/F4/SPIAdapterF4.h>
#include <cstdio>
#include <vector>


// Host tests for the F4 SPI adapter: the overrun report of a write, the clock of a blocking master read, the size limit of
// the 16-bit transfer counters, and continuous receive stopping without touching a write. The register model is in
// shim/Stm32F4SpiSim.h. Each interrupt is driven by hand, so every step is fixed.


namespace {


int failureCount = 0;

SPI_TypeDef regs;
std::vector<SPIAdapterF4::Error> errors;
int txInterruptCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestSpiAdapterF4.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestSpiAdapterF4.cpp:%d: check failed: %s (actual %llu, expected %llu)\n", line, expression, actual, expected);
	}
}


#define EXPECT(condition) Expect((condition), #condition, __LINE__)
#define EXPECT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual " == " #expected, __LINE__)


void ResetCase() {
	SimSpiResetModel();
	regs = SPI_TypeDef();
	errors.clear();
	txInterruptCount = 0;
}


void WireCallbacks(SPIAdapterF4 &adapter) {
	adapter.onError = [](SPIAdapterF4::Error error) {
		errors.push_back(error);
	};
	adapter.onInterrupt = [](SPIAdapterF4::Irq irq) {
		if (irq == SPIAdapterF4::Irq::Tx) {
			txInterruptCount++;
		}
	};
}


// A write only sends. The receive register fills with each byte and nobody reads it, so the overrun is expected on the
// device. The write is not a fault, and it must not be reported.
void TestWriteOnlyDoesNotReportOverrun() {
	ResetCase();
	SPIAdapterF4 adapter(&regs);
	WireCallbacks(adapter);
	uint8 data[3] = { 0x41, 0x42, 0x43 };

	EXPECT(adapter.WriteArrayAsync<uint8>(data, 3) == ResultStatus::ok);
	adapter.IrqHandler();
	adapter.IrqHandler();
	adapter.IrqHandler();

	EXPECT(simSpiWritten == std::vector<uint8>({ 0x41, 0x42, 0x43 }));
	EXPECT_EQ(errors.size(), 0);
	EXPECT_EQ(txInterruptCount, 1);
}



// An overrun during a read is still a fault: the byte that was read is lost.
void TestOverrunDuringReadIsReported() {
	ResetCase();
	SPIAdapterF4 adapter(&regs);
	WireCallbacks(adapter);
	uint8 buffer[1] = { 0 };

	EXPECT(adapter.ReadArrayAsync<uint8>(buffer, 1) == ResultStatus::ok);
	regs.SR |= SPI_SR_OVR;
	adapter.IrqHandler();

	EXPECT_EQ(errors.size(), 1);
	if (!errors.empty()) {
		EXPECT(errors[0] == SPIAdapterF4::Error::Overrun);
	}
}



// The transfer counters are 16 bits. A longer transfer is refused, and it is not cut to its low 16 bits.
void TestSizesAboveSixteenBitsAreRefused() {
	ResetCase();
	SPIAdapterF4 adapter(&regs);
	std::vector<uint8> big(65536, 0);

	EXPECT(adapter.ReadArrayAsync<uint8>(big.data(), 65536) == ResultStatus::outOfRange);
	EXPECT(adapter.WriteArrayAsync<uint8>(big.data(), 65536) == ResultStatus::outOfRange);
	EXPECT(adapter.WriteReadArrayAsync<uint8>(big.data(), big.data(), 65536) == ResultStatus::outOfRange);
	EXPECT(adapter.ReadArray<uint8>(big.data(), 65536) == ResultStatus::outOfRange);
	EXPECT(adapter.WriteArray<uint8>(big.data(), 65536) == ResultStatus::outOfRange);
	EXPECT(adapter.WriteReadArray<uint8>(big.data(), big.data(), 65536) == ResultStatus::outOfRange);
	EXPECT_EQ(simSpiWritten.size(), 0);
}



// The longest asynchronous transfer the 16-bit counters hold, 65535 bytes, is accepted by each asynchronous call.
void TestSizeOf65535IsAccepted() {
	ResetCase();
	std::vector<uint8> big(65535, 0);

	SPIAdapterF4 writer(&regs);
	EXPECT(writer.WriteArrayAsync<uint8>(big.data(), 65535) == ResultStatus::ok);

	SPIAdapterF4 reader(&regs);
	EXPECT(reader.ReadArrayAsync<uint8>(big.data(), 65535) == ResultStatus::ok);

	SPIAdapterF4 duplex(&regs);
	EXPECT(duplex.WriteReadArrayAsync<uint8>(big.data(), big.data(), 65535) == ResultStatus::ok);
}



// A master read has to run the clock: each byte is clocked out as 0xFF, and the received byte is taken after it.
void TestBlockingMasterReadRunsClock() {
	ResetCase();
	SPIAdapterF4 adapter(&regs);
	simSpiRxQueue = { 0x41, 0x42 };
	uint8 buffer[2] = { 0, 0 };

	EXPECT(adapter.ReadArray<uint8>(buffer, 2) == ResultStatus::ok);
	EXPECT(simSpiWritten == std::vector<uint8>({ 0xFF, 0xFF }));
	EXPECT_EQ(buffer[0], 0x41);
	EXPECT_EQ(buffer[1], 0x42);
}



// A clock change calls SetParameters again on the enabled instance. LL_SPI_Init accepts only a disabled instance, so the adapter
// must disable it first; otherwise the second call returns error and the clock never changes.
void TestSetParametersTwiceChangesTheClock() {
	ResetCase();
	SPIAdapterF4 adapter(&regs);
	SPIAdapterF4::Parameters parameters;
	parameters.maxSpeedHz = 1'000'000;
	EXPECT(adapter.SetParameters(parameters).IsOk());
	EXPECT((regs.CR1 & SPI_CR1_SPE) != 0);

	parameters.maxSpeedHz = 2'000'000;
	EXPECT(adapter.SetParameters(parameters).IsOk());
	EXPECT((regs.CR1 & SPI_CR1_SPE) != 0);
}



// A write leaves the last received byte in the receive register. The read that follows must discard it; otherwise the first read
// byte is the write phase's byte and every byte is shifted. The PSRAM ID read is a command/address write and then a three-byte read.
void TestWritePhaseByteIsDroppedBeforeRead() {
	ResetCase();
	SPIAdapterF4 adapter(&regs);
	simSpiRxQueue = { 0xA0, 0xA1, 0xA2, 0xA3, 0x11, 0x22, 0x33 };
	uint8 header[4] = { 0x9F, 0x00, 0x00, 0x00 };
	uint8 id[3] = { 0, 0, 0 };

	EXPECT(adapter.WriteArray<uint8>(header, 4) == ResultStatus::ok);
	EXPECT(adapter.ReadArray<uint8>(id, 3) == ResultStatus::ok);
	EXPECT_EQ(id[0], 0x11);
	EXPECT_EQ(id[1], 0x22);
	EXPECT_EQ(id[2], 0x33);
}



// The adapter in slave mode, which only receives when the master clocks a byte in. The test sets the mode through this subclass.
class SlaveAdapter : public SPIAdapterF4 {
public:
	SlaveAdapter(SPI_TypeDef *spi): SPIAdapterF4(spi) {
		parameters.mode = Mode::Slave;
	}
};


// A slave read waits for a byte the master never clocks in. The wait for the receive register runs out its timeout, and the
// read gives up. The wait counts its ticks in flag reads, so the tick moved by at least the timeout.
void TestSlaveReadTimesOutWithoutMasterClock() {
	ResetCase();
	SlaveAdapter adapter(&regs);
	adapter.SetTimeout(20);
	uint8 buffer[1] = { 0 };

	uint64 begin = System::GetTick();
	EXPECT(adapter.ReadArray<uint8>(buffer, 1) == ResultStatus::timeout);
	EXPECT(System::GetTick() - begin >= 20);
	EXPECT(simSpiWritten.empty());
}



// Aborting the receive stops the clock, and the wait for the bus to go idle runs out its timeout. The abort then goes on: it
// returns with the bus still busy.
void TestAbortWaitForIdleBusTimesOut() {
	ResetCase();
	SPIAdapterF4 adapter(&regs);
	adapter.SetTimeout(20);
	regs.SR = SPI_SR_BSY;

	uint64 begin = System::GetTick();
	adapter.AbortReceive();
	EXPECT(System::GetTick() - begin >= 20);
}



// A single Read() is a master read of one byte: the byte is clocked out as 0xFF, and the byte that comes back is returned.
void TestSingleReadClocksOneByte() {
	ResetCase();
	SPIAdapterF4 adapter(&regs);
	simSpiRxQueue = { 0x5A };

	Result<uint8> result = adapter.Read<uint8>();

	EXPECT(result.IsOk());
	EXPECT(simSpiWritten == std::vector<uint8>({ 0xFF }));
	if (result.IsOk()) {
		EXPECT_EQ(result.Value(), 0x5A);
	}
}



// An async read clocks 0xFF for each byte and fills the buffer in order. Both interrupts are off when the read has ended.
void TestAsyncReadClocksAndFillsBuffer() {
	ResetCase();
	SPIAdapterF4 adapter(&regs);
	WireCallbacks(adapter);
	simSpiRxQueue = { 0x41, 0x42 };
	uint8 buffer[2] = { 0, 0 };

	EXPECT(adapter.ReadArrayAsync<uint8>(buffer, 2) == ResultStatus::ok);

	// Each handler call serves the errors, the received byte and the next clock: three calls finish two bytes.
	for (uint32 step = 0; step < 3; step++) {
		adapter.IrqHandler();
	}

	EXPECT(simSpiWritten == std::vector<uint8>({ 0xFF, 0xFF }));
	EXPECT_EQ(buffer[0], 0x41);
	EXPECT_EQ(buffer[1], 0x42);
	EXPECT((regs.CR2 & (SPI_CR2_RXNEIE | SPI_CR2_TXEIE)) == 0);
	EXPECT_EQ(txInterruptCount, 0);
}



// Stopping continuous receive stops the receive side only. A write that is running keeps going.
void TestStopContinuousReceiveKeepsWriteRunning() {
	ResetCase();
	SPIAdapterF4 adapter(&regs);
	WireCallbacks(adapter);
	uint8 data[2] = { 0x51, 0x52 };

	EXPECT(adapter.SetContinuousAsyncRxMode(true) == ResultStatus::ok);
	EXPECT(adapter.WriteArrayAsync<uint8>(data, 2) == ResultStatus::ok);
	EXPECT(adapter.SetContinuousAsyncRxMode(false) == ResultStatus::ok);

	adapter.IrqHandler();
	adapter.IrqHandler();

	EXPECT(simSpiWritten == std::vector<uint8>({ 0x51, 0x52 }));
	EXPECT_EQ(txInterruptCount, 1);
	EXPECT_EQ(errors.size(), 0);
}


// The clock SetParameters returns, and ClockHz reports, is the bus clock divided by the prescaler it installs. A clock at 84 MHz
// with a 33 MHz limit takes the /4 prescaler: 21 MHz.
void TestReturnedClockIsTheInstalledPrescaler() {
	ResetCase();
	SPIAdapterF4 adapter(&regs, 84'000'000);
	SPIAdapterF4::Parameters parameters;
	parameters.maxSpeedHz = 33'000'000;
	Result<uint32> result = adapter.SetParameters(parameters);
	EXPECT(result.IsOk());
	EXPECT_EQ(result.Value(), 21'000'000);
	EXPECT_EQ(adapter.ClockHz(), 21'000'000);
}


// A limit below the lowest prescaler's clock installs the /256 prescaler, and the clock it returns is the bus clock over 256, not
// a register value. The bus clock is 84 MHz, so the clock is 328125 Hz.
void TestBelowRangeInstallsSlowestClock() {
	ResetCase();
	SPIAdapterF4 adapter(&regs, 84'000'000);
	SPIAdapterF4::Parameters parameters;
	parameters.maxSpeedHz = 100;
	Result<uint32> result = adapter.SetParameters(parameters);
	EXPECT(result.IsOk());
	EXPECT_EQ(result.Value(), 328'125);
	EXPECT_EQ(adapter.ClockHz(), 328'125);
}


// SetClock keeps the other parameters, and sets the fastest clock at or below its limit.
void TestSetClockKeepsParametersAndSetsLimit() {
	ResetCase();
	SPIAdapterF4 adapter(&regs, 84'000'000);
	SPIAdapterF4::Parameters parameters;
	parameters.maxSpeedHz = 1'000'000;
	EXPECT(adapter.SetParameters(parameters).IsOk());

	Result<uint32> result = adapter.SetClock(33'000'000);
	EXPECT(result.IsOk());
	EXPECT_EQ(result.Value(), 21'000'000);
	EXPECT_EQ(adapter.ClockHz(), 21'000'000);
	EXPECT((regs.CR1 & SPI_CR1_SPE) != 0);
}


// A port with no bus clock does not know its clock: it returns zero, and the clock is unknown.
void TestUnknownBusClockIsZero() {
	ResetCase();
	SPIAdapterF4 adapter(&regs);
	SPIAdapterF4::Parameters parameters;
	parameters.maxSpeedHz = 1'000'000;
	Result<uint32> result = adapter.SetParameters(parameters);
	EXPECT(result.IsOk());
	EXPECT_EQ(result.Value(), 0);
	EXPECT_EQ(adapter.ClockHz(), 0);
}


// Stands in for the chip-select pin. It records every drive of the pin, so a test can see whether a call touched it.
class RecordingChipSelect : public GPIOAdapter<> {
public:
	bool state = true;
	std::vector<bool> transitions;


	RecordingChipSelect() : GPIOAdapter(static_cast<uint8>(7)) { }


	ResultStatus Initialization() override {
		return ResultStatus::ok;
	}


	bool GetPinState() override {
		return state;
	}


	void SetPinState(bool value) override {
		state = value;
		transitions.push_back(value);
	}


	void TogglePinState() override {
		SetPinState(!state);
	}
};



// The counters hold 65535 bytes, which is 32767 items of two bytes. A count of 32768 items is 65536 bytes, so it is refused
// by every call, blocking or asynchronous, and nothing reaches the port.
void TestSixteenBitItemsAboveLimitAreRefused() {
	ResetCase();
	SPIAdapterF4 adapter(&regs);
	std::vector<uint16> big(32768, 0);

	EXPECT(adapter.WriteArray<uint16>(big.data(), 32768) == ResultStatus::outOfRange);
	EXPECT(adapter.ReadArray<uint16>(big.data(), 32768) == ResultStatus::outOfRange);
	EXPECT(adapter.WriteReadArray<uint16>(big.data(), big.data(), 32768) == ResultStatus::outOfRange);
	EXPECT(adapter.WriteArrayAsync<uint16>(big.data(), 32768) == ResultStatus::outOfRange);
	EXPECT(adapter.ReadArrayAsync<uint16>(big.data(), 32768) == ResultStatus::outOfRange);
	EXPECT(adapter.WriteReadArrayAsync<uint16>(big.data(), big.data(), 32768) == ResultStatus::outOfRange);
	EXPECT_EQ(simSpiWritten.size(), 0);
}


// 32767 items of two bytes are 65534 bytes, which the counters hold. Each call accepts that count.
void TestSixteenBitItemsAtLimitAreAccepted() {
	ResetCase();
	std::vector<uint16> big(32767, 0);

	SPIAdapterF4 writer(&regs);
	EXPECT(writer.WriteArrayAsync<uint16>(big.data(), 32767) == ResultStatus::ok);

	SPIAdapterF4 reader(&regs);
	EXPECT(reader.ReadArrayAsync<uint16>(big.data(), 32767) == ResultStatus::ok);

	SPIAdapterF4 duplex(&regs);
	EXPECT(duplex.WriteReadArrayAsync<uint16>(big.data(), big.data(), 32767) == ResultStatus::ok);

	ResetCase();
	SPIAdapterF4 blocking(&regs);
	EXPECT(blocking.WriteArray<uint16>(big.data(), 32767) == ResultStatus::ok);
}


// A receive register that never fills is a stuck RXNE. The master's read sends its first 0xFF, then gives up at the timeout, and
// the adapter is ready for the next read.
void TestStuckRxneTimesOut() {
	ResetCase();
	SPIAdapterF4 adapter(&regs);
	adapter.SetTimeout(20);
	simSpiRxneStuck = true;
	uint8 buffer[2] = { 0, 0 };

	uint64 begin = System::GetTick();
	EXPECT(adapter.ReadArray<uint8>(buffer, 2) == ResultStatus::timeout);
	EXPECT(System::GetTick() - begin >= 20);
	EXPECT(simSpiWritten == std::vector<uint8>({ 0xFF }));

	simSpiRxneStuck = false;
	regs.SR = 0;
	simSpiRxQueue = { 0x41 };
	uint8 next[1] = { 0 };
	EXPECT(adapter.ReadArray<uint8>(next, 1) == ResultStatus::ok);
	EXPECT_EQ(next[0], 0x41);
}



// A transmit register that never empties is a stuck TXE. A blocking write and a blocking read both give up at the timeout before
// they send their first byte.
void TestStuckTxeTimesOut() {
	ResetCase();
	SPIAdapterF4 adapter(&regs);
	adapter.SetTimeout(20);
	simSpiTxeStuck = true;
	uint8 data[3] = { 0x41, 0x42, 0x43 };
	uint8 buffer[2] = { 0, 0 };

	uint64 begin = System::GetTick();
	EXPECT(adapter.WriteArray<uint8>(data, 3) == ResultStatus::timeout);
	EXPECT(System::GetTick() - begin >= 20);
	EXPECT(simSpiWritten.empty());

	EXPECT(adapter.ReadArray<uint8>(buffer, 2) == ResultStatus::timeout);
	EXPECT(simSpiWritten.empty());
}



// A refused blocking call returns before its chip select is asserted, so the pin keeps its state and is never driven.
void TestBlockingRefusalLeavesChipSelectUntouched() {
	ResetCase();
	RecordingChipSelect chipSelect;
	SPIAdapterF4 adapter(&regs);
	SPIAdapterF4::Parameters parameters;
	parameters.chipSelectPin = &chipSelect;
	EXPECT(adapter.SetParameters(parameters).IsOk());
	chipSelect.transitions.clear();
	bool stateBefore = chipSelect.state;
	std::vector<uint16> big(32768, 0);

	EXPECT(adapter.WriteArray<uint16>(big.data(), 32768) == ResultStatus::outOfRange);
	EXPECT(adapter.ReadArray<uint16>(big.data(), 32768) == ResultStatus::outOfRange);
	EXPECT(adapter.WriteReadArray<uint16>(big.data(), big.data(), 32768) == ResultStatus::outOfRange);
	EXPECT(chipSelect.transitions.empty());
	EXPECT(chipSelect.state == stateBefore);
}


// Read<T>() takes no count: it reads one item into its one-item result. A count argument does not compile, so an overflow of
// that result cannot be written, and the check is made at compile time.
template<typename Adapter>
concept ReadTakesCount = requires(Adapter &adapter) { adapter.template Read<uint8>(3); };

static_assert(!ReadTakesCount<SPIAdapterF4>, "SPIAdapter::Read<T>() takes no count");


} // namespace


int main() {
	TestWriteOnlyDoesNotReportOverrun();
	TestOverrunDuringReadIsReported();
	TestSizesAboveSixteenBitsAreRefused();
	TestSizeOf65535IsAccepted();
	TestSixteenBitItemsAboveLimitAreRefused();
	TestSixteenBitItemsAtLimitAreAccepted();
	TestBlockingRefusalLeavesChipSelectUntouched();
	TestStuckRxneTimesOut();
	TestStuckTxeTimesOut();
	TestBlockingMasterReadRunsClock();
	TestSetParametersTwiceChangesTheClock();
	TestWritePhaseByteIsDroppedBeforeRead();
	TestSlaveReadTimesOutWithoutMasterClock();
	TestAbortWaitForIdleBusTimesOut();
	TestSingleReadClocksOneByte();
	TestAsyncReadClocksAndFillsBuffer();
	TestStopContinuousReceiveKeepsWriteRunning();
	TestReturnedClockIsTheInstalledPrescaler();
	TestBelowRangeInstallsSlowestClock();
	TestSetClockKeepsParametersAndSetsLimit();
	TestUnknownBusClockIsZero();

	if (failureCount != 0) {
		std::fprintf(stderr, "%d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("all SPI checks passed\n");
	return 0;
}
