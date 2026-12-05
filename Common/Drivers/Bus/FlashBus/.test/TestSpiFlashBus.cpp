#include <Drivers/Bus/FlashBus/SpiFlashBus.h>
#include "FakeSpi.h"
#include <cstdio>
#include <vector>


// Host tests of the plain SPI memory bus, over the SPI fake of the register bus. Each transaction must come out as one chip-select
// window with the bytes of the command, the address, the mode bytes, the dummy clocks and the data, in that order. A transaction
// the plain bus cannot carry is refused before any byte is sent.


namespace {


int failureCount = 0;


void ExpectEqual(long long actual, long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestSpiFlashBus.cpp:%d: %s is %lld, expected %lld\n", line, expression, actual, expected);
	}
}


#define FB_EQ(actual, expected) ExpectEqual(static_cast<long long>(actual), static_cast<long long>(expected), #actual, __LINE__)


// A fake SPI whose writes are refused, to check that the chip select is released after a failed transfer.
struct RefusingSpi {
	std::vector<FakeSpiEvent> events;


	void Continuous(bool enable) {
		events.push_back(FakeSpiEvent{ enable ? FakeSpiKind::Select : FakeSpiKind::Release, std::vector<uint8>() });
	}


	template<typename DataType>
	ResultStatus WriteArray(const DataType* buffer, uint32 size) {
		(void)buffer;
		(void)size;
		return ResultStatus::busError;
	}


	template<typename DataType>
	ResultStatus ReadArray(DataType* buffer, uint32 size) {
		(void)buffer;
		(void)size;
		return ResultStatus::busError;
	}
};


FlashTransaction Command(uint8 opcode) {
	FlashTransaction transaction;
	transaction.opcode = opcode;
	return transaction;
}


// The bytes the window sent, in order, with the number of chip-select windows opened and closed.
struct Window {
	std::vector<uint8> written;
	int selects = 0;
	int releases = 0;
	std::size_t events = 0;
};


Window Summarise(const std::vector<FakeSpiEvent>& events) {
	Window window;
	window.events = events.size();
	for (const FakeSpiEvent& event : events) {
		if (event.kind == FakeSpiKind::Select) {
			window.selects++;
		} else if (event.kind == FakeSpiKind::Release) {
			window.releases++;
		} else if (event.kind == FakeSpiKind::Write) {
			window.written.insert(window.written.end(), event.bytes.begin(), event.bytes.end());
		}
	}
	return window;
}


void ExpectBytes(const std::vector<uint8>& actual, const std::vector<uint8>& expected, const char* name, int line) {
	if (actual.size() != expected.size()) {
		failureCount++;
		std::fprintf(stderr, "TestSpiFlashBus.cpp:%d: %s has %zu bytes, expected %zu\n", line, name, actual.size(), expected.size());
		return;
	}
	for (std::size_t index = 0; index < actual.size(); index++) {
		if (actual[index] != expected[index]) {
			failureCount++;
			std::fprintf(stderr, "TestSpiFlashBus.cpp:%d: %s byte %zu is 0x%02X, expected 0x%02X\n", line, name, index,
				actual[index], expected[index]);
			return;
		}
	}
}


#define FB_BYTES(actual, ...) ExpectBytes(actual, __VA_ARGS__, #actual, __LINE__)


// A write enable is one window with one byte, the opcode, and no address.
void TestCommandOpcodeOnly() {
	FakeSpiAdapter spi;
	SpiFlashBus<FakeSpiAdapter> bus(spi);
	FB_EQ(bus.Command(Command(0x06)), ResultStatus::ok);

	Window window = Summarise(spi.events);
	FB_EQ(window.selects, 1);
	FB_EQ(window.releases, 1);
	FB_BYTES(window.written, std::vector<uint8>{ 0x06 });
}


// A sector erase carries a 3-byte address, most significant byte first, and nothing after it.
void TestCommandThreeByteAddress() {
	FakeSpiAdapter spi;
	SpiFlashBus<FakeSpiAdapter> bus(spi);
	FlashTransaction transaction = Command(0x20);
	transaction.address = 0x123456;
	transaction.addressBytes = 3;
	FB_EQ(bus.Command(transaction), ResultStatus::ok);

	FB_BYTES(Summarise(spi.events).written, std::vector<uint8>{ 0x20, 0x12, 0x34, 0x56 });
}


// A 4-byte address sends four bytes, the top byte first, so the whole 32-bit value goes out.
void TestCommandFourByteAddress() {
	FakeSpiAdapter spi;
	SpiFlashBus<FakeSpiAdapter> bus(spi);
	FlashTransaction transaction = Command(0x12);
	transaction.address = 0x01020304;
	transaction.addressBytes = 4;
	FB_EQ(bus.Command(transaction), ResultStatus::ok);

	FB_BYTES(Summarise(spi.events).written, std::vector<uint8>{ 0x12, 0x01, 0x02, 0x03, 0x04 });
}


// A 1-byte address (an EEPROM of the 25xx family) sends the one byte after the opcode.
void TestCommandOneByteAddress() {
	FakeSpiAdapter spi;
	SpiFlashBus<FakeSpiAdapter> bus(spi);
	FlashTransaction transaction = Command(0x03);
	transaction.address = 0x7F;
	transaction.addressBytes = 1;
	FB_EQ(bus.Command(transaction), ResultStatus::ok);

	FB_BYTES(Summarise(spi.events).written, std::vector<uint8>{ 0x03, 0x7F });
}


// A 2-byte address (an EEPROM of the 25xx family) sends the high byte first, then the low byte, with no dummy clocks between.
void TestCommandTwoByteAddress() {
	FakeSpiAdapter spi;
	SpiFlashBus<FakeSpiAdapter> bus(spi);
	FlashTransaction transaction = Command(0x02);
	transaction.address = 0x1234;
	transaction.addressBytes = 2;
	std::vector<uint8> data{ 0xAB, 0xCD };
	FB_EQ(bus.Write(transaction, data), ResultStatus::ok);

	Window window = Summarise(spi.events);
	FB_EQ(window.selects, 1);
	FB_EQ(window.releases, 1);
	FB_BYTES(window.written, std::vector<uint8>{ 0x02, 0x12, 0x34, 0xAB, 0xCD });
}


// An address that does not fit the byte count, or a byte count that is not 0 to 4, is refused before a byte is sent.
void TestAddressRefused() {
	FakeSpiAdapter spi;
	SpiFlashBus<FakeSpiAdapter> bus(spi);

	FlashTransaction tooBig = Command(0x20);
	tooBig.address = 0x1000000;
	tooBig.addressBytes = 3;
	FB_EQ(bus.Command(tooBig), ResultStatus::invalidParameter);

	FlashTransaction noBytes = Command(0x20);
	noBytes.address = 1;
	noBytes.addressBytes = 0;
	FB_EQ(bus.Command(noBytes), ResultStatus::invalidParameter);

	FlashTransaction oneByteTooBig = Command(0x20);
	oneByteTooBig.address = 0x100;
	oneByteTooBig.addressBytes = 1;
	FB_EQ(bus.Command(oneByteTooBig), ResultStatus::invalidParameter);

	FlashTransaction twoByteTooBig = Command(0x20);
	twoByteTooBig.address = 0x10000;
	twoByteTooBig.addressBytes = 2;
	FB_EQ(bus.Command(twoByteTooBig), ResultStatus::invalidParameter);

	FlashTransaction fiveBytes = Command(0x20);
	fiveBytes.addressBytes = 5;
	FB_EQ(bus.Command(fiveBytes), ResultStatus::invalidParameter);

	FB_EQ(Summarise(spi.events).events, 0);
}


// A fast read: opcode, 3-byte address, one dummy byte (8 clocks), then the data the device sends back.
void TestReadWithDummyClocks() {
	FakeSpiAdapter spi;
	spi.reply = std::vector<uint8>{ 0xA1, 0xA2, 0xA3 };
	SpiFlashBus<FakeSpiAdapter> bus(spi);

	FlashTransaction transaction = Command(0x0B);
	transaction.address = 0x000100;
	transaction.addressBytes = 3;
	transaction.dummyCycles = 8;
	std::vector<uint8> data(3, 0);
	FB_EQ(bus.Read(transaction, data), ResultStatus::ok);

	Window window = Summarise(spi.events);
	FB_EQ(window.selects, 1);
	FB_EQ(window.releases, 1);
	FB_BYTES(window.written, std::vector<uint8>{ 0x0B, 0x00, 0x01, 0x00, 0xFF });
	FB_BYTES(data, std::vector<uint8>{ 0xA1, 0xA2, 0xA3 });
}


// Dummy clocks that are not whole bytes cannot be sent on a byte-wide bus, so the transaction is refused and nothing is sent.
void TestDummyClocksNotWholeBytes() {
	FakeSpiAdapter spi;
	SpiFlashBus<FakeSpiAdapter> bus(spi);

	FlashTransaction transaction = Command(0x0B);
	transaction.dummyCycles = 4;
	std::vector<uint8> data(1, 0);
	FB_EQ(bus.Read(transaction, data), ResultStatus::notSupported);
	FB_EQ(Summarise(spi.events).events, 0);
}


// A page program: the opcode, the address and the data go out in one window, and the mode bytes sit between the address and the
// data.
void TestWriteWithModeBytes() {
	FakeSpiAdapter spi;
	SpiFlashBus<FakeSpiAdapter> bus(spi);

	FlashTransaction transaction = Command(0x02);
	transaction.address = 0x000010;
	transaction.addressBytes = 3;
	transaction.alternateBytes = 1;
	transaction.alternate = 0xA5000000u;
	std::vector<uint8> data{ 0x11, 0x22 };
	FB_EQ(bus.Write(transaction, data), ResultStatus::ok);

	Window window = Summarise(spi.events);
	FB_EQ(window.selects, 1);
	FB_EQ(window.releases, 1);
	FB_BYTES(window.written, std::vector<uint8>{ 0x02, 0x00, 0x00, 0x10, 0xA5, 0x11, 0x22 });
}


// Any line width above single, and double data rate, are refused before a byte is sent. Each phase is checked on its own.
void TestWiderLinesRefused() {
	FakeSpiAdapter spi;
	SpiFlashBus<FakeSpiAdapter> bus(spi);

	FlashTransaction dualOpcode = Command(0x3B);
	dualOpcode.opcodeLines = FlashLines::dual;
	FB_EQ(bus.Command(dualOpcode), ResultStatus::notSupported);

	FlashTransaction quadAddress = Command(0x6B);
	quadAddress.addressBytes = 3;
	quadAddress.addressLines = FlashLines::quad;
	FB_EQ(bus.Command(quadAddress), ResultStatus::notSupported);

	FlashTransaction octalData = Command(0x0B);
	octalData.dataLines = FlashLines::octal;
	std::vector<uint8> data(1, 0);
	FB_EQ(bus.Read(octalData, data), ResultStatus::notSupported);

	FlashTransaction ddr = Command(0x0D);
	ddr.dtr = true;
	FB_EQ(bus.Command(ddr), ResultStatus::notSupported);

	FB_EQ(Summarise(spi.events).events, 0);
}


// A chip index other than 0 is refused, because the plain bus has one chip.
void TestChipIndexRefused() {
	FakeSpiAdapter spi;
	SpiFlashBus<FakeSpiAdapter> bus(spi);

	FlashTransaction transaction = Command(0x06);
	transaction.chip = 1;
	FB_EQ(bus.Command(transaction), ResultStatus::invalidParameter);
	FB_EQ(bus.ChipCount(), 1);
	FB_EQ(Summarise(spi.events).events, 0);
}


// The bus reports single lines and no double data rate.
void TestCapabilities() {
	FakeSpiAdapter spi;
	spi.clockHz = 84'000'000;
	SpiFlashBus<FakeSpiAdapter> bus(spi);
	FB_EQ(bus.MaxLines(), FlashLines::single);
	FB_EQ(bus.SupportsDtr(), false);
	FB_EQ(bus.CanLimitClock(), true);
}


// When the adapter refuses a write, the chip select is still released.
void TestReleaseOnFailure() {
	RefusingSpi spi;
	SpiFlashBus<RefusingSpi> bus(spi);

	FlashTransaction transaction = Command(0x20);
	transaction.address = 0;
	transaction.addressBytes = 3;
	FB_EQ(bus.Command(transaction), ResultStatus::busError);

	int selects = 0;
	int releases = 0;
	for (const FakeSpiEvent& event : spi.events) {
		if (event.kind == FakeSpiKind::Select) {
			selects++;
		} else if (event.kind == FakeSpiKind::Release) {
			releases++;
		}
	}
	FB_EQ(selects, 1);
	FB_EQ(releases, 1);
}


// A fake SPI with no clock setter: the bus must still build over it, and it must refuse a clock limit it cannot check.
struct NoClockSpi {
	std::vector<FakeSpiEvent> events;


	void Continuous(bool enable) {
		events.push_back(FakeSpiEvent{ enable ? FakeSpiKind::Select : FakeSpiKind::Release, std::vector<uint8>() });
	}


	template<typename DataType>
	ResultStatus WriteArray(const DataType* buffer, uint32 size) {
		FakeSpiEvent event{ FakeSpiKind::Write, std::vector<uint8>() };
		for (uint32 index = 0; index < size; index++) {
			event.bytes.push_back(static_cast<uint8>(buffer[index]));
		}
		events.push_back(event);
		return ResultStatus::ok;
	}


	template<typename DataType>
	ResultStatus ReadArray(DataType* buffer, uint32 size) {
		(void)buffer;
		(void)size;
		return ResultStatus::ok;
	}
};


// A fake SPI with a clock whose writes fail, to check that the bus restores its clock after an error.
struct RefusingClockSpi {
	std::vector<FakeSpiEvent> events;
	std::vector<uint32> setClockRequests;
	uint32 clockHz = 84'000'000;


	Result<uint32> SetClock(uint32 maxSpeedHz) {
		setClockRequests.push_back(maxSpeedHz);
		clockHz = maxSpeedHz;
		return Ok<uint32>(clockHz);
	}


	uint32 ClockHz() const {
		return clockHz;
	}


	void Continuous(bool enable) {
		events.push_back(FakeSpiEvent{ enable ? FakeSpiKind::Select : FakeSpiKind::Release, std::vector<uint8>() });
	}


	template<typename DataType>
	ResultStatus WriteArray(const DataType* buffer, uint32 size) {
		(void)buffer;
		(void)size;
		return ResultStatus::busError;
	}


	template<typename DataType>
	ResultStatus ReadArray(DataType* buffer, uint32 size) {
		(void)buffer;
		(void)size;
		return ResultStatus::busError;
	}
};


void ExpectClocks(const std::vector<uint32>& actual, const std::vector<uint32>& expected, const char* name, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestSpiFlashBus.cpp:%d: %s differs: %zu entries, expected %zu\n", line, name, actual.size(),
			expected.size());
	}
}


#define FB_CLOCKS(actual, ...) ExpectClocks(actual, __VA_ARGS__, #actual, __LINE__)


// A transaction with a limit below the bus clock sets the limit for its window, then restores the bus clock.
void TestClockLimitRunsAtLimitAndRestores() {
	FakeSpiAdapter spi;
	spi.clockHz = 84'000'000;
	SpiFlashBus<FakeSpiAdapter> bus(spi);

	FlashTransaction transaction = Command(0x9F);
	transaction.maxClockHz = 33'000'000;
	FB_EQ(bus.Command(transaction), ResultStatus::ok);

	FB_CLOCKS(spi.setClockRequests, std::vector<uint32>{ 33'000'000, 84'000'000 });
	FB_CLOCKS(spi.windowClocks, std::vector<uint32>{ 33'000'000 });
	FB_EQ(spi.ClockHz(), 84'000'000);
}


// A read takes the same path: its window runs at the limit and the bus clock is restored after it.
void TestClockLimitOnRead() {
	FakeSpiAdapter spi;
	spi.clockHz = 84'000'000;
	spi.reply = std::vector<uint8>{ 0x0D, 0x5D, 0x52 };
	SpiFlashBus<FakeSpiAdapter> bus(spi);

	FlashTransaction transaction = Command(0x9F);
	transaction.maxClockHz = 33'000'000;
	std::array<uint8, 3> id{};
	FB_EQ(bus.Read(transaction, std::span<uint8>(id)), ResultStatus::ok);

	FB_BYTES(std::vector<uint8>(id.begin(), id.end()), std::vector<uint8>{ 0x0D, 0x5D, 0x52 });
	FB_CLOCKS(spi.windowClocks, std::vector<uint32>{ 33'000'000 });
	FB_CLOCKS(spi.setClockRequests, std::vector<uint32>{ 33'000'000, 84'000'000 });
	FB_EQ(spi.ClockHz(), 84'000'000);
}


// A limit at or above the bus clock, or no limit, does not switch the clock.
void TestClockNoSwitchWhenNotNeeded() {
	FakeSpiAdapter spi;
	spi.clockHz = 33'000'000;
	SpiFlashBus<FakeSpiAdapter> bus(spi);

	FlashTransaction equal = Command(0x9F);
	equal.maxClockHz = 33'000'000;
	FB_EQ(bus.Command(equal), ResultStatus::ok);

	FlashTransaction above = Command(0x03);
	above.maxClockHz = 84'000'000;
	FB_EQ(bus.Command(above), ResultStatus::ok);

	FB_EQ(bus.Command(Command(0x06)), ResultStatus::ok);

	FB_CLOCKS(spi.setClockRequests, std::vector<uint32>{});
	FB_CLOCKS(spi.windowClocks, std::vector<uint32>{ 33'000'000, 33'000'000, 33'000'000 });
}


// A window that fails still restores the bus clock, and the error is the one the window returned.
void TestClockRestoredAfterError() {
	RefusingClockSpi spi;
	SpiFlashBus<RefusingClockSpi> bus(spi);

	FlashTransaction transaction = Command(0x9F);
	transaction.maxClockHz = 33'000'000;
	FB_EQ(bus.Command(transaction), ResultStatus::busError);

	FB_CLOCKS(spi.setClockRequests, std::vector<uint32>{ 33'000'000, 84'000'000 });
	FB_EQ(spi.ClockHz(), 84'000'000);
	FB_EQ(spi.events.size(), 2);
}


// The port's nearest clock is 40 MHz, above the 33 MHz limit: the transaction is refused before any byte is sent, and the
// clock is restored.
void TestClockLimitBelowPortRefused() {
	FakeSpiAdapter spi;
	spi.clockHz = 84'000'000;
	spi.minClockHz = 40'000'000;
	SpiFlashBus<FakeSpiAdapter> bus(spi);

	FlashTransaction transaction = Command(0x9F);
	transaction.maxClockHz = 33'000'000;
	FB_EQ(bus.Command(transaction), ResultStatus::notSupported);

	FB_EQ(spi.events.size(), 0);
	FB_CLOCKS(spi.setClockRequests, std::vector<uint32>{ 33'000'000, 84'000'000 });
	FB_EQ(spi.ClockHz(), 84'000'000);
}


// An adapter with no clock setter refuses a transaction with a limit, before any byte is sent. A transaction with no limit runs.
void TestClockLimitRefusedWithoutSetter() {
	NoClockSpi spi;
	SpiFlashBus<NoClockSpi> bus(spi);

	FB_EQ(bus.CanLimitClock(), false);

	FlashTransaction transaction = Command(0x9F);
	transaction.maxClockHz = 33'000'000;
	FB_EQ(bus.Command(transaction), ResultStatus::notSupported);
	FB_EQ(spi.events.size(), 0);

	FB_EQ(bus.Command(Command(0x06)), ResultStatus::ok);
	FB_EQ(spi.events.size(), 3);
}


// An adapter with a clock setter whose clock is unknown (ClockHz is 0) cannot limit the clock, so the bus says so. The default fake has
// a clock of 0.
void TestCanLimitClockNeedsKnownClock() {
	FakeSpiAdapter spi;
	SpiFlashBus<FakeSpiAdapter> bus(spi);
	FB_EQ(bus.CanLimitClock(), false);

	spi.clockHz = 84'000'000;
	FB_EQ(bus.CanLimitClock(), true);
}


// A bus whose clock is unknown (zero) cannot check a limit, so the transaction is refused before any byte is sent.
void TestClockLimitRefusedWithUnknownClock() {
	FakeSpiAdapter spi;
	SpiFlashBus<FakeSpiAdapter> bus(spi);

	FlashTransaction transaction = Command(0x9F);
	transaction.maxClockHz = 33'000'000;
	FB_EQ(bus.Command(transaction), ResultStatus::notSupported);
	FB_EQ(spi.events.size(), 0);
	FB_CLOCKS(spi.setClockRequests, std::vector<uint32>{});
}


} // namespace


int main() {
	TestCommandOpcodeOnly();
	TestCommandThreeByteAddress();
	TestCommandFourByteAddress();
	TestCommandOneByteAddress();
	TestCommandTwoByteAddress();
	TestAddressRefused();
	TestReadWithDummyClocks();
	TestDummyClocksNotWholeBytes();
	TestWriteWithModeBytes();
	TestWiderLinesRefused();
	TestChipIndexRefused();
	TestCapabilities();
	TestReleaseOnFailure();
	TestClockLimitRunsAtLimitAndRestores();
	TestClockLimitOnRead();
	TestClockNoSwitchWhenNotNeeded();
	TestClockRestoredAfterError();
	TestClockLimitBelowPortRefused();
	TestClockLimitRefusedWithoutSetter();
	TestClockLimitRefusedWithUnknownClock();
	TestCanLimitClockNeedsKnownClock();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestSpiFlashBus: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestSpiFlashBus: all checks passed\n");
	return 0;
}
