#pragma once
// Host scenarios of the STM32F1 SPI adapter: the overrun report of a write, the clock of a blocking master read, the size limit of
// the 16-bit transfer counters, and continuous receive stopping without touching a write. A test includes VHAL.h, the register
// model (shim/Stm32F1SpiSim.h) and its adapter, then calls RunSpiScenarios<Adapter>(name). Each interrupt is driven by hand, so
// every step is fixed.
#include <Adapter/Port/STM32/F1/SPIAdapterF1.h>
#include <cstdio>
#include <vector>


namespace SpiAdapterScenarios {




inline int failureCount = 0;
inline const char* scenarioName = "";

inline SPI_TypeDef regs;
inline std::vector<SPIAdapterF1::Error> errors;
inline int txInterruptCount = 0;


inline void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestSpiAdapter%s: line %d: check failed: %s\n", scenarioName, line, expression);
	}
}


inline void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestSpiAdapter%s: line %d: check failed: %s (actual %llu, expected %llu)\n", scenarioName, line, expression, actual, expected);
	}
}


#define EXPECT(condition) Expect((condition), #condition, __LINE__)
#define EXPECT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual " == " #expected, __LINE__)


inline void ResetCase() {
	SimSpiResetModel();
	regs = SPI_TypeDef();
	errors.clear();
	txInterruptCount = 0;
}


template<typename Adapter>
inline void WireCallbacks(Adapter &adapter) {
	adapter.onError = [](Adapter::Error error) {
		errors.push_back(error);
	};
	adapter.onInterrupt = [](Adapter::Irq irq) {
		if (irq == Adapter::Irq::Tx) {
			txInterruptCount++;
		}
	};
}


// A write only sends. The receive register fills with each byte and nobody reads it, so the overrun is expected on the
// device. The write is not a fault, and it must not be reported.
template<typename Adapter>
inline void TestWriteOnlyDoesNotReportOverrun() {
	ResetCase();
	Adapter adapter(&regs);
	WireCallbacks(adapter);
	uint8 data[3] = { 0x41, 0x42, 0x43 };

	EXPECT(adapter.template WriteArrayAsync<uint8>(data, 3) == ResultStatus::ok);
	adapter.IrqHandler();
	adapter.IrqHandler();
	adapter.IrqHandler();

	EXPECT(simSpiWritten == std::vector<uint8>({ 0x41, 0x42, 0x43 }));
	EXPECT_EQ(errors.size(), 0);
	EXPECT_EQ(txInterruptCount, 1);
}



// An overrun during a read is still a fault: the byte that was read is lost.
template<typename Adapter>
inline void TestOverrunDuringReadIsReported() {
	ResetCase();
	Adapter adapter(&regs);
	WireCallbacks(adapter);
	uint8 buffer[1] = { 0 };

	EXPECT(adapter.template ReadArrayAsync<uint8>(buffer, 1) == ResultStatus::ok);
	regs.SR |= SPI_SR_OVR;
	adapter.IrqHandler();

	EXPECT_EQ(errors.size(), 1);
	if (!errors.empty()) {
		EXPECT(errors[0] == Adapter::Error::Overrun);
	}
}



// The transfer counters are 16 bits. A longer transfer is refused, and it is not cut to its low 16 bits.
template<typename Adapter>
inline void TestSizesAboveSixteenBitsAreRefused() {
	ResetCase();
	Adapter adapter(&regs);
	std::vector<uint8> big(65536, 0);

	EXPECT(adapter.template ReadArrayAsync<uint8>(big.data(), 65536) == ResultStatus::outOfRange);
	EXPECT(adapter.template WriteArrayAsync<uint8>(big.data(), 65536) == ResultStatus::outOfRange);
	EXPECT(adapter.template WriteReadArrayAsync<uint8>(big.data(), big.data(), 65536) == ResultStatus::outOfRange);
	EXPECT(adapter.template ReadArray<uint8>(big.data(), 65536) == ResultStatus::outOfRange);
	EXPECT(adapter.template WriteArray<uint8>(big.data(), 65536) == ResultStatus::outOfRange);
	EXPECT(adapter.template WriteReadArray<uint8>(big.data(), big.data(), 65536) == ResultStatus::outOfRange);
	EXPECT_EQ(simSpiWritten.size(), 0);
}



// The longest asynchronous transfer the 16-bit counters hold, 65535 bytes, is accepted by each asynchronous call.
template<typename Adapter>
inline void TestSizeOf65535IsAccepted() {
	ResetCase();
	std::vector<uint8> big(65535, 0);

	Adapter writer(&regs);
	EXPECT(writer.template WriteArrayAsync<uint8>(big.data(), 65535) == ResultStatus::ok);

	Adapter reader(&regs);
	EXPECT(reader.template ReadArrayAsync<uint8>(big.data(), 65535) == ResultStatus::ok);

	Adapter duplex(&regs);
	EXPECT(duplex.template WriteReadArrayAsync<uint8>(big.data(), big.data(), 65535) == ResultStatus::ok);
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
template<typename Adapter>
inline void TestSixteenBitItemsAboveLimitAreRefused() {
	ResetCase();
	Adapter adapter(&regs);
	std::vector<uint16> big(32768, 0);

	EXPECT(adapter.template WriteArray<uint16>(big.data(), 32768) == ResultStatus::outOfRange);
	EXPECT(adapter.template ReadArray<uint16>(big.data(), 32768) == ResultStatus::outOfRange);
	EXPECT(adapter.template WriteReadArray<uint16>(big.data(), big.data(), 32768) == ResultStatus::outOfRange);
	EXPECT(adapter.template WriteArrayAsync<uint16>(big.data(), 32768) == ResultStatus::outOfRange);
	EXPECT(adapter.template ReadArrayAsync<uint16>(big.data(), 32768) == ResultStatus::outOfRange);
	EXPECT(adapter.template WriteReadArrayAsync<uint16>(big.data(), big.data(), 32768) == ResultStatus::outOfRange);
	EXPECT_EQ(simSpiWritten.size(), 0);
}



// 32767 items of two bytes are 65534 bytes, which the counters hold. Each call accepts that count.
template<typename Adapter>
inline void TestSixteenBitItemsAtLimitAreAccepted() {
	ResetCase();
	std::vector<uint16> big(32767, 0);

	Adapter writer(&regs);
	EXPECT(writer.template WriteArrayAsync<uint16>(big.data(), 32767) == ResultStatus::ok);

	Adapter reader(&regs);
	EXPECT(reader.template ReadArrayAsync<uint16>(big.data(), 32767) == ResultStatus::ok);

	Adapter duplex(&regs);
	EXPECT(duplex.template WriteReadArrayAsync<uint16>(big.data(), big.data(), 32767) == ResultStatus::ok);

	ResetCase();
	Adapter blocking(&regs);
	EXPECT(blocking.template WriteArray<uint16>(big.data(), 32767) == ResultStatus::ok);
}



// A refused blocking call returns before its chip select is asserted, so the pin keeps its state and is never driven.
template<typename Adapter>
inline void TestBlockingRefusalLeavesChipSelectUntouched() {
	ResetCase();
	RecordingChipSelect chipSelect;
	Adapter adapter(&regs);
	typename Adapter::Parameters parameters;
	parameters.chipSelectPin = &chipSelect;
	EXPECT(adapter.SetParameters(parameters).IsOk());
	chipSelect.transitions.clear();
	bool stateBefore = chipSelect.state;
	std::vector<uint16> big(32768, 0);

	EXPECT(adapter.template WriteArray<uint16>(big.data(), 32768) == ResultStatus::outOfRange);
	EXPECT(adapter.template ReadArray<uint16>(big.data(), 32768) == ResultStatus::outOfRange);
	EXPECT(adapter.template WriteReadArray<uint16>(big.data(), big.data(), 32768) == ResultStatus::outOfRange);
	EXPECT(chipSelect.transitions.empty());
	EXPECT(chipSelect.state == stateBefore);
}



// A master read has to run the clock: each byte is clocked out as 0xFF, and the received byte is taken after it.
template<typename Adapter>
inline void TestBlockingMasterReadRunsClock() {
	ResetCase();
	Adapter adapter(&regs);
	simSpiRxQueue = { 0x41, 0x42 };
	uint8 buffer[2] = { 0, 0 };

	EXPECT(adapter.template ReadArray<uint8>(buffer, 2) == ResultStatus::ok);
	EXPECT(simSpiWritten == std::vector<uint8>({ 0xFF, 0xFF }));
	EXPECT_EQ(buffer[0], 0x41);
	EXPECT_EQ(buffer[1], 0x42);
}



// A clock change calls SetParameters again on the enabled instance. LL_SPI_Init accepts only a disabled instance, so the adapter
// must disable it first; otherwise the second call returns error and the clock never changes.
template<typename Adapter>
inline void TestSetParametersTwiceChangesTheClock() {
	ResetCase();
	Adapter adapter(&regs);
	typename Adapter::Parameters parameters;
	parameters.maxSpeedHz = 1'000'000;
	EXPECT(adapter.SetParameters(parameters).IsOk());
	EXPECT((regs.CR1 & SPI_CR1_SPE) != 0);

	parameters.maxSpeedHz = 2'000'000;
	EXPECT(adapter.SetParameters(parameters).IsOk());
	EXPECT((regs.CR1 & SPI_CR1_SPE) != 0);
}



// A write leaves the last received byte in the receive register. The read that follows must discard it; otherwise the first read
// byte is the write phase's byte and every byte is shifted. The PSRAM ID read is a command/address write and then a three-byte read.
template<typename Adapter>
inline void TestWritePhaseByteIsDroppedBeforeRead() {
	ResetCase();
	Adapter adapter(&regs);
	simSpiRxQueue = { 0xA0, 0xA1, 0xA2, 0xA3, 0x11, 0x22, 0x33 };
	uint8 header[4] = { 0x9F, 0x00, 0x00, 0x00 };
	uint8 id[3] = { 0, 0, 0 };

	EXPECT(adapter.template WriteArray<uint8>(header, 4) == ResultStatus::ok);
	EXPECT(adapter.template ReadArray<uint8>(id, 3) == ResultStatus::ok);
	EXPECT_EQ(id[0], 0x11);
	EXPECT_EQ(id[1], 0x22);
	EXPECT_EQ(id[2], 0x33);
}



// The adapter in slave mode, which only receives when the master clocks a byte in. The test sets the mode through this subclass.
template<typename Adapter>
class SlaveAdapter : public Adapter {
public:
	SlaveAdapter(SPI_TypeDef *spi): Adapter(spi) {
		this->parameters.mode = Adapter::Mode::Slave;
	}
};


// A slave read waits for a byte the master never clocks in. The wait for the receive register runs out its timeout, and the
// read gives up. The wait counts its ticks in flag reads, so the tick moved by at least the timeout.
template<typename Adapter>
inline void TestSlaveReadTimesOutWithoutMasterClock() {
	ResetCase();
	SlaveAdapter<Adapter> adapter(&regs);
	adapter.SetTimeout(20);
	uint8 buffer[1] = { 0 };

	uint64 begin = System::GetTick();
	EXPECT(adapter.template ReadArray<uint8>(buffer, 1) == ResultStatus::timeout);
	EXPECT(System::GetTick() - begin >= 20);
	EXPECT(simSpiWritten.empty());
}



// Aborting the receive stops the clock, and the wait for the bus to go idle runs out its timeout. The abort then goes on: it
// returns with the bus still busy.
template<typename Adapter>
inline void TestAbortWaitForIdleBusTimesOut() {
	ResetCase();
	Adapter adapter(&regs);
	adapter.SetTimeout(20);
	regs.SR = SPI_SR_BSY;

	uint64 begin = System::GetTick();
	adapter.AbortReceive();
	EXPECT(System::GetTick() - begin >= 20);
}



// A single Read() is a master read of one byte: the byte is clocked out as 0xFF, and the byte that comes back is returned.
template<typename Adapter>
inline void TestSingleReadClocksOneByte() {
	ResetCase();
	Adapter adapter(&regs);
	simSpiRxQueue = { 0x5A };

	Result<uint8> result = adapter.template Read<uint8>();

	EXPECT(result.IsOk());
	EXPECT(simSpiWritten == std::vector<uint8>({ 0xFF }));
	if (result.IsOk()) {
		EXPECT_EQ(result.Value(), 0x5A);
	}
}



// An async read clocks 0xFF for each byte and fills the buffer in order. Both interrupts are off when the read has ended.
template<typename Adapter>
inline void TestAsyncReadClocksAndFillsBuffer() {
	ResetCase();
	Adapter adapter(&regs);
	WireCallbacks(adapter);
	simSpiRxQueue = { 0x41, 0x42 };
	uint8 buffer[2] = { 0, 0 };

	EXPECT(adapter.template ReadArrayAsync<uint8>(buffer, 2) == ResultStatus::ok);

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
template<typename Adapter>
inline void TestStopContinuousReceiveKeepsWriteRunning() {
	ResetCase();
	Adapter adapter(&regs);
	WireCallbacks(adapter);
	uint8 data[2] = { 0x51, 0x52 };

	EXPECT(adapter.SetContinuousAsyncRxMode(true) == ResultStatus::ok);
	EXPECT(adapter.template WriteArrayAsync<uint8>(data, 2) == ResultStatus::ok);
	EXPECT(adapter.SetContinuousAsyncRxMode(false) == ResultStatus::ok);

	adapter.IrqHandler();
	adapter.IrqHandler();

	EXPECT(simSpiWritten == std::vector<uint8>({ 0x51, 0x52 }));
	EXPECT_EQ(txInterruptCount, 1);
	EXPECT_EQ(errors.size(), 0);
}


// The clock SetParameters returns, and ClockHz reports, is the bus clock divided by the prescaler it installs. A clock at 84 MHz
// with a 33 MHz limit takes the /4 prescaler: 21 MHz.
template<typename Adapter>
inline void TestReturnedClockIsTheInstalledPrescaler() {
	ResetCase();
	Adapter adapter(&regs, 84'000'000);
	typename Adapter::Parameters parameters;
	parameters.maxSpeedHz = 33'000'000;
	Result<uint32> result = adapter.SetParameters(parameters);
	EXPECT(result.IsOk());
	EXPECT_EQ(result.Value(), 21'000'000);
	EXPECT_EQ(adapter.ClockHz(), 21'000'000);
}


// A limit below the lowest prescaler's clock installs the /256 prescaler, and the clock it returns is the bus clock over 256, not
// a register value. The bus clock is 84 MHz, so the clock is 328125 Hz.
template<typename Adapter>
inline void TestBelowRangeInstallsSlowestClock() {
	ResetCase();
	Adapter adapter(&regs, 84'000'000);
	typename Adapter::Parameters parameters;
	parameters.maxSpeedHz = 100;
	Result<uint32> result = adapter.SetParameters(parameters);
	EXPECT(result.IsOk());
	EXPECT_EQ(result.Value(), 328'125);
	EXPECT_EQ(adapter.ClockHz(), 328'125);
}


// SetClock keeps the other parameters, and sets the fastest clock at or below its limit.
template<typename Adapter>
inline void TestSetClockKeepsParametersAndSetsLimit() {
	ResetCase();
	Adapter adapter(&regs, 84'000'000);
	typename Adapter::Parameters parameters;
	parameters.maxSpeedHz = 1'000'000;
	EXPECT(adapter.SetParameters(parameters).IsOk());

	Result<uint32> result = adapter.SetClock(33'000'000);
	EXPECT(result.IsOk());
	EXPECT_EQ(result.Value(), 21'000'000);
	EXPECT_EQ(adapter.ClockHz(), 21'000'000);
	EXPECT((regs.CR1 & SPI_CR1_SPE) != 0);
}


// A port with no bus clock does not know its clock: it returns zero, and the clock is unknown.
template<typename Adapter>
inline void TestUnknownBusClockIsZero() {
	ResetCase();
	Adapter adapter(&regs);
	typename Adapter::Parameters parameters;
	parameters.maxSpeedHz = 1'000'000;
	Result<uint32> result = adapter.SetParameters(parameters);
	EXPECT(result.IsOk());
	EXPECT_EQ(result.Value(), 0);
	EXPECT_EQ(adapter.ClockHz(), 0);
}


template<typename Adapter>
int RunSpiScenarios(const char* name) {
	scenarioName = name;
	failureCount = 0;

	TestWriteOnlyDoesNotReportOverrun<Adapter>();
	TestOverrunDuringReadIsReported<Adapter>();
	TestSizesAboveSixteenBitsAreRefused<Adapter>();
	TestSizeOf65535IsAccepted<Adapter>();
	TestSixteenBitItemsAboveLimitAreRefused<Adapter>();
	TestSixteenBitItemsAtLimitAreAccepted<Adapter>();
	TestBlockingRefusalLeavesChipSelectUntouched<Adapter>();
	TestBlockingMasterReadRunsClock<Adapter>();
	TestSetParametersTwiceChangesTheClock<Adapter>();
	TestWritePhaseByteIsDroppedBeforeRead<Adapter>();
	TestSlaveReadTimesOutWithoutMasterClock<Adapter>();
	TestAbortWaitForIdleBusTimesOut<Adapter>();
	TestSingleReadClocksOneByte<Adapter>();
	TestAsyncReadClocksAndFillsBuffer<Adapter>();
	TestStopContinuousReceiveKeepsWriteRunning<Adapter>();
	TestReturnedClockIsTheInstalledPrescaler<Adapter>();
	TestBelowRangeInstallsSlowestClock<Adapter>();
	TestSetClockKeepsParametersAndSetsLimit<Adapter>();
	TestUnknownBusClockIsZero<Adapter>();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestSpiAdapter%s: %d check(s) failed\n", name, failureCount);
		return 1;
	}

	std::printf("TestSpiAdapter%s: all checks passed\n", name);
	return 0;
}




}
