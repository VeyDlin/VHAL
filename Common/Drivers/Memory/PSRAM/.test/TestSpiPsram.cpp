#include <Drivers/Bus/FlashBus/SpiFlashBus.h>
#include <Drivers/Memory/PSRAM/IC/APS6404L.h>
#include <Drivers/Memory/PSRAM/SpiPsram.h>
#include "SimSpiPsram.h"
#include "RecordTests.h"
#include <array>
#include <cstdio>
#include <vector>


// Host tests of the serial PSRAM driver over the chip model of this folder and the plain SPI bus. Every test asserts that the model
// counted no breach: no window over tCEM, no page crossing, no ID without a reset, no unknown or quad command. The capacity is
// 8 MiB and the page is 1 KiB; the clock and the CE# bound of the model and of the driver are the same in each test.


namespace {


int failureCount = 0;


void ExpectEqual(long long actual, long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestSpiPsram.cpp:%d: %s is %lld, expected %lld\n", line, expression, actual, expected);
	}
}


#define PSRAM_EQ(actual, expected) ExpectEqual(static_cast<long long>(actual), static_cast<long long>(expected), #actual, __LINE__)


constexpr uint32 capacityBytes = 8u * 1024u * 1024u;
constexpr uint32 pageBytes = 1024;


SimPsramFixture Fixture(uint32 clockHz, uint32 ceMaxUs) {
	SimPsramFixture fixture;
	fixture.clockHz = clockHz;
	fixture.ceMaxUs = ceMaxUs;
	return fixture;
}


SpiPsram::Config Config(uint32 clockHz, uint32 ceMaxUs) {
	SpiPsram::Config config;
	config.part = &SpiPsramIC::APS6404L;
	config.clockHz = clockHz;
	config.ceMaxUs = ceMaxUs;
	return config;
}


// The Part and the clock only, so ceMaxUs keeps its default of 3 us.
SpiPsram::Config DefaultConfig(uint32 clockHz) {
	SpiPsram::Config config;
	config.part = &SpiPsramIC::APS6404L;
	config.clockHz = clockHz;
	return config;
}


// No breach was counted by the model: no window over tCEM, no page crossing (the driver splits at the page edge), no ID without a
// reset or above its clock, no slow or quad command, no incomplete or out-of-range command.
void ExpectNoBreach(const SimPsramCounters& counters, int line) {
	ExpectEqual(counters.ceLowTooLong, 0, "ceLowTooLong", line);
	ExpectEqual(counters.pageCrossings, 0, "pageCrossings", line);
	ExpectEqual(counters.pageCrossAbove84, 0, "pageCrossAbove84", line);
	ExpectEqual(counters.idWithoutReset, 0, "idWithoutReset", line);
	ExpectEqual(counters.idAboveLimit, 0, "idAboveLimit", line);
	ExpectEqual(counters.slowReads, 0, "slowReads", line);
	ExpectEqual(counters.slowReadAboveLimit, 0, "slowReadAboveLimit", line);
	ExpectEqual(counters.addressBeyondCapacity, 0, "addressBeyondCapacity", line);
	ExpectEqual(counters.incompleteCommand, 0, "incompleteCommand", line);
	ExpectEqual(counters.commandBeforePowerUp, 0, "commandBeforePowerUp", line);
	ExpectEqual(counters.unknownCommands, 0, "unknownCommands", line);
	ExpectEqual(counters.quadCommands, 0, "quadCommands", line);
	ExpectEqual(counters.wrapToggles, 0, "wrapToggles", line);
	ExpectEqual(counters.resetWithoutEnable, 0, "resetWithoutEnable", line);
	ExpectEqual(counters.resetCancels, 0, "resetCancels", line);
}


#define PSRAM_NO_BREACH(chip) ExpectNoBreach((chip).Counters(), __LINE__)


std::vector<uint8> Pattern(std::size_t size) {
	std::vector<uint8> data(size, 0);
	for (std::size_t index = 0; index < size; index++) {
		data[index] = static_cast<uint8>((index * 37u + 11u) & 0xFFu);
	}
	return data;
}


// A bus that forwards every transaction to the plain bus under it, and records the opcode and the clock limit of each one.
class RecordingBus : public IFlashBus {
public:
	struct Sent {
		uint8 opcode = 0;
		uint32 maxClockHz = 0;
	};


private:
	IFlashBus& inner;
	std::vector<Sent> sent;


public:
	explicit RecordingBus(IFlashBus& under) : inner(under) {
	}


	// The clock limit of the first transaction with the opcode, or 0xFFFFFFFF when none was sent.
	uint32 LimitOf(uint8 opcode) const {
		for (const Sent& entry : sent) {
			if (entry.opcode == opcode) {
				return entry.maxClockHz;
			}
		}
		return 0xFFFFFFFFu;
	}


	FlashLines MaxLines() const override {
		return inner.MaxLines();
	}


	bool SupportsDtr() const override {
		return inner.SupportsDtr();
	}


	uint32 ChipCount() const override {
		return inner.ChipCount();
	}


	bool CanLimitClock() const override {
		return inner.CanLimitClock();
	}


	ResultStatus Command(const FlashTransaction& transaction) override {
		Record(transaction);
		return inner.Command(transaction);
	}


	ResultStatus Write(const FlashTransaction& transaction, std::span<const uint8> data) override {
		Record(transaction);
		return inner.Write(transaction, data);
	}


	ResultStatus Read(const FlashTransaction& transaction, std::span<uint8> data) override {
		Record(transaction);
		return inner.Read(transaction, data);
	}


private:
	void Record(const FlashTransaction& transaction) {
		Sent entry;
		entry.opcode = transaction.opcode;
		entry.maxClockHz = transaction.maxClockHz;
		sent.push_back(entry);
	}
};


// Init resets the part, reads the ID and sets the capacity. The ID read is the eight-byte answer of the board part.
void TestInit() {
	VhalSim::SetMs(0);
	SimSpiPsram chip(Fixture(25'000'000, 8));
	SpiFlashBus<SimSpiPsram> bus(chip);
	SpiPsram psram(bus, Config(25'000'000, 8));

	PSRAM_EQ(psram.Init(), ResultStatus::ok);
	PSRAM_EQ(psram.GetCapacity(), capacityBytes);
	PSRAM_EQ(psram.GetIdentity().id[0], 0x0D);
	PSRAM_EQ(psram.GetIdentity().id[1], 0x5D);
	PSRAM_EQ(psram.GetIdentity().id[2], 0x52);
	PSRAM_EQ(psram.GetIdentity().id[7], 0);
	PSRAM_EQ(psram.GetIdentity().knownGoodDie, 1);
	PSRAM_EQ(psram.GetIdentity().densityCode, 0x40);
	PSRAM_EQ(chip.Counters().resets, 1);
	PSRAM_EQ(chip.Counters().idReads, 1);
	PSRAM_EQ(chip.Counters().commands, 3);
	PSRAM_EQ(chip.Counters().maxBytesInWindow, 7);
	PSRAM_NO_BREACH(chip);
}


// The default CE# bound of 3 us fits the 12-byte ID window at 33 MHz, so the default Config initialises at 33 MHz.
void TestInitDefaultCeAt33() {
	VhalSim::SetMs(0);
	SimSpiPsram chip(Fixture(33'000'000, 3));
	SpiFlashBus<SimSpiPsram> bus(chip);
	SpiPsram::Config config;
	config.part = &SpiPsramIC::APS6404L;
	config.clockHz = 33'000'000;
	SpiPsram psram(bus, config);

	PSRAM_EQ(psram.Init(), ResultStatus::ok);
	PSRAM_EQ(psram.GetCapacity(), capacityBytes);
	PSRAM_EQ(chip.Counters().maxBytesInWindow, 7);
	PSRAM_NO_BREACH(chip);
}


// At 25 MHz and the default 3 us the seven-byte ID window of Init fits, so the default Config initialises and reads the three
// bytes its check needs.
void TestInitDefaultAt25() {
	VhalSim::SetMs(0);
	SimSpiPsram chip(Fixture(25'000'000, 3));
	SpiFlashBus<SimSpiPsram> bus(chip);
	SpiPsram psram(bus, DefaultConfig(25'000'000));

	PSRAM_EQ(psram.Init(), ResultStatus::ok);
	PSRAM_EQ(psram.GetCapacity(), capacityBytes);
	PSRAM_EQ(psram.GetIdentity().id[0], 0x0D);
	PSRAM_EQ(psram.GetIdentity().id[1], 0x5D);
	PSRAM_EQ(psram.GetIdentity().id[2], 0x52);
	PSRAM_EQ(psram.GetIdentity().id[7], 0);
	PSRAM_EQ(chip.Counters().maxBytesInWindow, 7);
	PSRAM_NO_BREACH(chip);
}


// The seven-byte ID window needs about 18.8 MHz at 3 us: 19 MHz initialises and 18.7 MHz, just below the exact bound, is refused
// before any byte is sent.
void TestInitIdWindowBoundary() {
	VhalSim::SetMs(0);
	SimSpiPsram above(Fixture(19'000'000, 3));
	SpiFlashBus<SimSpiPsram> aboveBus(above);
	SpiPsram abovePsram(aboveBus, DefaultConfig(19'000'000));
	PSRAM_EQ(abovePsram.Init(), ResultStatus::ok);
	PSRAM_EQ(abovePsram.GetCapacity(), capacityBytes);
	PSRAM_EQ(above.Counters().maxBytesInWindow, 7);
	PSRAM_NO_BREACH(above);

	VhalSim::SetMs(0);
	SimSpiPsram below(Fixture(18'700'000, 3));
	SpiFlashBus<SimSpiPsram> belowBus(below);
	SpiPsram belowPsram(belowBus, DefaultConfig(18'700'000));
	PSRAM_EQ(belowPsram.Init(), ResultStatus::invalidParameter);
	PSRAM_EQ(belowPsram.GetCapacity(), 0);
	PSRAM_EQ(below.Counters().commands, 0);
}


// The exact seven-byte ID window needs 18.811 MHz at 3 us: 18.81 MHz is refused by the exact bound, and 18.82 MHz is accepted.
// The 32-bit window formula must keep the verdict at 18.81, 25 and 33 MHz; 25 and 33 are the two default tests above.
void TestInitIdWindowAtExactBoundary() {
	VhalSim::SetMs(0);
	SimSpiPsram below(Fixture(18'810'000, 3));
	SpiFlashBus<SimSpiPsram> belowBus(below);
	SpiPsram belowPsram(belowBus, DefaultConfig(18'810'000));
	PSRAM_EQ(belowPsram.Init(), ResultStatus::invalidParameter);
	PSRAM_EQ(below.Counters().commands, 0);

	VhalSim::SetMs(0);
	SimSpiPsram above(Fixture(18'820'000, 3));
	SpiFlashBus<SimSpiPsram> aboveBus(above);
	SpiPsram abovePsram(aboveBus, DefaultConfig(18'820'000));
	PSRAM_EQ(abovePsram.Init(), ResultStatus::ok);
	PSRAM_EQ(above.Counters().maxBytesInWindow, 7);
}


// A data clock above the part's maximum (133 MHz, ESP 1) is invalidParameter, and so is a clock above a lower part maximum. The Read ID
// maximum (33 MHz) is no longer the bound of the data clock: the ID transfers run at it through their own limit.
void TestInitRefusesClock() {
	VhalSim::SetMs(0);
	SimSpiPsram chip(Fixture(25'000'000, 8));
	SpiFlashBus<SimSpiPsram> bus(chip);
	SpiPsram psram(bus, Config(134'000'000, 8));
	PSRAM_EQ(psram.Init(), ResultStatus::invalidParameter);
	PSRAM_EQ(chip.Counters().commands, 0);

	SpiPsramChip slowPart = SpiPsramIC::APS6404L;
	slowPart.maxClockHz = 20'000'000;
	SpiPsram::Config config = Config(25'000'000, 8);
	config.part = &slowPart;
	SpiPsram slow(bus, config);
	PSRAM_EQ(slow.Init(), ResultStatus::invalidParameter);
	PSRAM_EQ(chip.Counters().commands, 0);
}


// Init at the part's fast-read clock: the reset windows and the data run at 133 MHz, and the Read ID window runs at 33 MHz, its limit.
// The model records the clock of every window and counts no clock change inside one. The data after Init reads back at 133 MHz.
void TestInitSlowIdFastData() {
	VhalSim::SetMs(0);
	SimSpiPsram chip(Fixture(133'000'000, 8));
	SpiFlashBus<SimSpiPsram> bus(chip);
	SpiPsram psram(bus, Config(133'000'000, 8));
	PSRAM_EQ(psram.Init(), ResultStatus::ok);
	PSRAM_EQ(chip.Counters().idReads, 1);

	const std::vector<uint32>& windows = chip.WindowClocks();
	PSRAM_EQ(windows.size(), 3);
	if (windows.size() == 3) {
		PSRAM_EQ(windows[0], 133'000'000);
		PSRAM_EQ(windows[1], 133'000'000);
		PSRAM_EQ(windows[2], 33'000'000);
	}
	PSRAM_EQ(chip.SetClocks().size(), 2);
	PSRAM_EQ(chip.ClockHz(), 133'000'000);

	std::vector<uint8> data = Pattern(16);
	PSRAM_EQ(psram.Write(0, data), ResultStatus::ok);
	std::vector<uint8> readBack(16, 0);
	PSRAM_EQ(psram.Read(0, readBack), ResultStatus::ok);
	PSRAM_EQ(readBack == data, 1);
	PSRAM_EQ(chip.WindowClocks().back(), 133'000'000);
	PSRAM_EQ(chip.Counters().clockChangeInWindow, 0);
	PSRAM_NO_BREACH(chip);
}


// The bus runs above Config::clockHz. Every window the driver sends runs at the configured clock: the reset windows, the Read ID
// window at its 33 MHz limit (the lower of the two), and the data windows at 133 MHz, not at the 168 MHz bus clock. No clock change
// happens inside a window.
void TestDataClockIsConfigured() {
	VhalSim::SetMs(0);
	SimSpiPsram chip(Fixture(168'000'000, 8));
	SpiFlashBus<SimSpiPsram> bus(chip);
	SpiPsram psram(bus, Config(133'000'000, 8));
	PSRAM_EQ(psram.Init(), ResultStatus::ok);

	const std::vector<uint32>& windows = chip.WindowClocks();
	PSRAM_EQ(windows.size(), 3);
	if (windows.size() == 3) {
		PSRAM_EQ(windows[0], 133'000'000);
		PSRAM_EQ(windows[1], 133'000'000);
		PSRAM_EQ(windows[2], 33'000'000);
	}

	std::size_t beforeData = windows.size();
	std::vector<uint8> data = Pattern(16);
	PSRAM_EQ(psram.Write(0, data), ResultStatus::ok);
	std::vector<uint8> readBack(16, 0);
	PSRAM_EQ(psram.Read(0, readBack), ResultStatus::ok);
	PSRAM_EQ(readBack == data, 1);
	PSRAM_EQ(windows.size() - beforeData, 2);
	for (std::size_t index = beforeData; index < windows.size(); index++) {
		PSRAM_EQ(windows[index], 133'000'000);
	}
	PSRAM_EQ(chip.Counters().clockChangeInWindow, 0);
	PSRAM_NO_BREACH(chip);
}


// A bus with a clock setter carries the limits: the Read ID transfer runs at min(clockHz, 33 MHz) and the data transfers at clockHz.
// The 24 MHz case runs on a bus at 84 MHz and the 133 MHz case on one at 168 MHz, each above its data clock, so the clamp sets the
// window clock.
void TestSetterBusLimits() {
	VhalSim::SetMs(0);
	SimSpiPsram low(Fixture(84'000'000, 8));
	SpiFlashBus<SimSpiPsram> lowPlain(low);
	RecordingBus lowBus(lowPlain);
	SpiPsram lowPsram(lowBus, Config(24'000'000, 8));
	PSRAM_EQ(lowPsram.Init(), ResultStatus::ok);
	PSRAM_EQ(lowBus.LimitOf(0x9F), 24'000'000);
	PSRAM_EQ(lowBus.LimitOf(0x66), 24'000'000);
	std::vector<uint8> lowData = Pattern(16);
	PSRAM_EQ(lowPsram.Write(0, lowData), ResultStatus::ok);
	PSRAM_EQ(lowBus.LimitOf(0x02), 24'000'000);
	PSRAM_EQ(low.WindowClocks()[0], 24'000'000);
	PSRAM_EQ(low.WindowClocks()[2], 24'000'000);
	PSRAM_EQ(low.WindowClocks().back(), 24'000'000);
	PSRAM_EQ(low.Counters().clockChangeInWindow, 0);
	PSRAM_NO_BREACH(low);

	VhalSim::SetMs(0);
	SimSpiPsram high(Fixture(168'000'000, 8));
	SpiFlashBus<SimSpiPsram> highPlain(high);
	RecordingBus highBus(highPlain);
	SpiPsram highPsram(highBus, Config(133'000'000, 8));
	PSRAM_EQ(highPsram.Init(), ResultStatus::ok);
	PSRAM_EQ(highBus.LimitOf(0x9F), 33'000'000);
	PSRAM_EQ(highBus.LimitOf(0x66), 133'000'000);
	std::vector<uint8> highData = Pattern(16);
	PSRAM_EQ(highPsram.Write(0, highData), ResultStatus::ok);
	PSRAM_EQ(highBus.LimitOf(0x02), 133'000'000);
	PSRAM_EQ(high.WindowClocks()[2], 33'000'000);
	PSRAM_EQ(high.WindowClocks().back(), 133'000'000);
	PSRAM_EQ(high.Counters().clockChangeInWindow, 0);
	PSRAM_NO_BREACH(high);
}


// An adapter with the window calls of the sim and no clock setter, so the bus built over it cannot limit the clock.
class NoSetterSim {
private:
	SimSpiPsram& inner;


public:
	explicit NoSetterSim(SimSpiPsram& chip) : inner(chip) {
	}


	void Continuous(bool enable) {
		inner.Continuous(enable);
	}


	template<typename DataType>
	ResultStatus WriteArray(const DataType* buffer, uint32 size) {
		return inner.WriteArray(buffer, size);
	}


	template<typename DataType>
	ResultStatus ReadArray(DataType* buffer, uint32 size) {
		return inner.ReadArray(buffer, size);
	}
};


// An adapter with a clock setter whose clock is unknown: ClockHz returns 0 (as the ESP32 port does), and SetClock forwards to the sim.
class UnknownClockSim {
private:
	SimSpiPsram& inner;


public:
	explicit UnknownClockSim(SimSpiPsram& chip) : inner(chip) {
	}


	void Continuous(bool enable) {
		inner.Continuous(enable);
	}


	template<typename DataType>
	ResultStatus WriteArray(const DataType* buffer, uint32 size) {
		return inner.WriteArray(buffer, size);
	}


	template<typename DataType>
	ResultStatus ReadArray(DataType* buffer, uint32 size) {
		return inner.ReadArray(buffer, size);
	}


	Result<uint32> SetClock(uint32 hz) {
		return inner.SetClock(hz);
	}


	uint32 ClockHz() const {
		return 0;
	}
};


// A bus whose clock is unknown can set it but cannot report it, so it cannot limit the clock: no transfer carries a limit, and Init
// works at 33 MHz and refuses 34 MHz before any command.
void TestUnknownClockBus33And34() {
	VhalSim::SetMs(0);
	SimSpiPsram chip(Fixture(33'000'000, 3));
	UnknownClockSim adapter(chip);
	SpiFlashBus<UnknownClockSim> plain(adapter);
	PSRAM_EQ(plain.CanLimitClock(), false);
	RecordingBus bus(plain);
	SpiPsram psram(bus, Config(33'000'000, 3));
	PSRAM_EQ(psram.Init(), ResultStatus::ok);
	PSRAM_EQ(bus.LimitOf(0x9F), 0);
	std::vector<uint8> data = Pattern(16);
	PSRAM_EQ(psram.Write(0, data), ResultStatus::ok);
	std::vector<uint8> readBack(16, 0);
	PSRAM_EQ(psram.Read(0, readBack), ResultStatus::ok);
	PSRAM_EQ(readBack == data, 1);
	PSRAM_EQ(bus.LimitOf(0x02), 0);
	PSRAM_NO_BREACH(chip);

	VhalSim::SetMs(0);
	SimSpiPsram fast(Fixture(34'000'000, 3));
	UnknownClockSim fastAdapter(fast);
	SpiFlashBus<UnknownClockSim> fastPlain(fastAdapter);
	SpiPsram refused(fastPlain, Config(34'000'000, 3));
	PSRAM_EQ(refused.Init(), ResultStatus::invalidParameter);
	PSRAM_EQ(fast.Counters().commands, 0);
}


// A bus with no clock setter carries no limits: every transfer has maxClockHz 0, and the bus runs at the clock the caller set. Init
// and a data transfer work at 33 MHz, the Read ID maximum, and Init refuses 34 MHz before any command.
void TestNoSetterBusAt33And34() {
	VhalSim::SetMs(0);
	SimSpiPsram chip(Fixture(33'000'000, 3));
	NoSetterSim adapter(chip);
	SpiFlashBus<NoSetterSim> plain(adapter);
	PSRAM_EQ(plain.CanLimitClock(), false);
	RecordingBus bus(plain);
	SpiPsram psram(bus, Config(33'000'000, 3));
	PSRAM_EQ(psram.Init(), ResultStatus::ok);
	PSRAM_EQ(psram.GetCapacity(), capacityBytes);
	PSRAM_EQ(bus.LimitOf(0x9F), 0);
	PSRAM_EQ(bus.LimitOf(0x66), 0);
	std::vector<uint8> data = Pattern(16);
	PSRAM_EQ(psram.Write(0, data), ResultStatus::ok);
	std::vector<uint8> readBack(16, 0);
	PSRAM_EQ(psram.Read(0, readBack), ResultStatus::ok);
	PSRAM_EQ(readBack == data, 1);
	PSRAM_EQ(bus.LimitOf(0x02), 0);
	PSRAM_EQ(chip.Counters().idReads, 1);
	PSRAM_NO_BREACH(chip);

	VhalSim::SetMs(0);
	SimSpiPsram fast(Fixture(34'000'000, 3));
	NoSetterSim fastAdapter(fast);
	SpiFlashBus<NoSetterSim> fastPlain(fastAdapter);
	SpiPsram refused(fastPlain, Config(34'000'000, 3));
	PSRAM_EQ(refused.Init(), ResultStatus::invalidParameter);
	PSRAM_EQ(fast.Counters().commands, 0);
}


// The other configuration refusals: no part, a chip not on the bus, a zero clock, a zero CE# bound, a window too small and a part
// with no capacity or page.
void TestInitRefusals() {
	VhalSim::SetMs(0);
	SimSpiPsram chip(Fixture(25'000'000, 8));
	SpiFlashBus<SimSpiPsram> bus(chip);

	SpiPsram::Config noPart = Config(25'000'000, 8);
	noPart.part = nullptr;
	SpiPsram first(bus, noPart);
	PSRAM_EQ(first.Init(), ResultStatus::invalidParameter);

	SpiPsram::Config badChip = Config(25'000'000, 8);
	badChip.chipIndex = 1;
	SpiPsram second(bus, badChip);
	PSRAM_EQ(second.Init(), ResultStatus::invalidParameter);

	SpiPsram third(bus, Config(0, 8));
	PSRAM_EQ(third.Init(), ResultStatus::invalidParameter);

	SpiPsram fourth(bus, Config(25'000'000, 0));
	PSRAM_EQ(fourth.Init(), ResultStatus::invalidParameter);

	SpiPsram fifth(bus, Config(25'000'000, 1));
	PSRAM_EQ(fifth.Init(), ResultStatus::invalidParameter);

	SpiPsram sixth(bus, Config(25'000'000, 2'000'000));
	PSRAM_EQ(sixth.Init(), ResultStatus::invalidParameter);

	SpiPsramChip emptyPart = SpiPsramIC::APS6404L;
	emptyPart.capacity = 0;
	SpiPsram::Config emptyConfig = Config(25'000'000, 8);
	emptyConfig.part = &emptyPart;
	SpiPsram seventh(bus, emptyConfig);
	PSRAM_EQ(seventh.Init(), ResultStatus::invalidParameter);

	SpiPsramChip noPage = SpiPsramIC::APS6404L;
	noPage.pageBytes = 0;
	SpiPsram::Config noPageConfig = Config(25'000'000, 8);
	noPageConfig.part = &noPage;
	SpiPsram eighth(bus, noPageConfig);
	PSRAM_EQ(eighth.Init(), ResultStatus::invalidParameter);

	// The page split uses a mask, so a page size that is not a power of two is refused before a command.
	SpiPsramChip oddPage = SpiPsramIC::APS6404L;
	oddPage.pageBytes = 1000;
	SpiPsram::Config oddPageConfig = Config(25'000'000, 8);
	oddPageConfig.part = &oddPage;
	SpiPsram ninth(bus, oddPageConfig);
	PSRAM_EQ(ninth.Init(), ResultStatus::invalidParameter);

	// A CE# bound of one second at 33 MHz would make the microseconds-times-kilohertz product overflow 32 bits, so Init refuses
	// it rather than compute a window from a wrapped product.
	SpiPsram wideCe(bus, Config(33'000'000, 1'000'000));
	PSRAM_EQ(wideCe.Init(), ResultStatus::invalidParameter);

	PSRAM_EQ(chip.Counters().commands, 0);
}


// A vendor ID, a fail KGD and a 32 Mbit density are notRecognized; the capacity stays empty and the calls are noInit.
void TestInitRefusesWrongPart() {
	VhalSim::SetMs(0);
	SimPsramFixture fixture = Fixture(25'000'000, 8);
	fixture.id[0] = 0x0E;
	SimSpiPsram vendorChip(fixture);
	SpiFlashBus<SimSpiPsram> vendorBus(vendorChip);
	SpiPsram vendor(vendorBus, Config(25'000'000, 8));
	PSRAM_EQ(vendor.Init(), ResultStatus::notRecognized);
	PSRAM_EQ(vendor.GetCapacity(), 0);
	PSRAM_EQ(vendor.Read(0, std::span<uint8>()), ResultStatus::noInit);

	SimPsramFixture failFixture = Fixture(25'000'000, 8);
	failFixture.id[1] = 0x55;
	SimSpiPsram failChip(failFixture);
	SpiFlashBus<SimSpiPsram> failBus(failChip);
	SpiPsram fail(failBus, Config(25'000'000, 8));
	PSRAM_EQ(fail.Init(), ResultStatus::notRecognized);

	SimPsramFixture densityFixture = Fixture(25'000'000, 8);
	densityFixture.id[2] = 0x32;
	SimSpiPsram densityChip(densityFixture);
	SpiFlashBus<SimSpiPsram> densityBus(densityChip);
	SpiPsram density(densityBus, Config(25'000'000, 8));
	PSRAM_EQ(density.Init(), ResultStatus::notRecognized);
}


// A bus that answers all FF or all 00 has no part, and Init reports notExist.
void TestInitNoPart() {
	VhalSim::SetMs(0);
	SimPsramFixture allFf = Fixture(25'000'000, 8);
	allFf.id = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
	SimSpiPsram ffChip(allFf);
	SpiFlashBus<SimSpiPsram> ffBus(ffChip);
	SpiPsram ff(ffBus, Config(25'000'000, 8));
	PSRAM_EQ(ff.Init(), ResultStatus::notExist);

	SimPsramFixture all00 = Fixture(25'000'000, 8);
	all00.id = { 0, 0, 0, 0, 0, 0, 0, 0 };
	SimSpiPsram zeroChip(all00);
	SpiFlashBus<SimSpiPsram> zeroBus(zeroChip);
	SpiPsram zero(zeroBus, Config(25'000'000, 8));
	PSRAM_EQ(zero.Init(), ResultStatus::notExist);
}


// A write and a read of 40 bytes across a page edge: the driver splits at the page, so no window crosses it.
void TestReadWriteAcrossPage() {
	VhalSim::SetMs(0);
	SimSpiPsram chip(Fixture(25'000'000, 8));
	SpiFlashBus<SimSpiPsram> bus(chip);
	SpiPsram psram(bus, Config(25'000'000, 8));
	PSRAM_EQ(psram.Init(), ResultStatus::ok);
	chip.ClearCounters();

	std::vector<uint8> pattern = Pattern(40);
	PSRAM_EQ(psram.Write(0x3F0, pattern), ResultStatus::ok);
	std::vector<uint8> read(40, 0);
	PSRAM_EQ(psram.Read(0x3F0, read), ResultStatus::ok);
	for (std::size_t index = 0; index < pattern.size(); index++) {
		PSRAM_EQ(read[index], pattern[index]);
	}

	PSRAM_EQ(chip.Counters().writes, 3);
	PSRAM_EQ(chip.Counters().reads, 3);
	PSRAM_EQ(chip.Counters().maxBytesInWindow, 24);
	PSRAM_NO_BREACH(chip);
}


// The time of a window outside its bits comes out of the bound. At 48 MHz and 3 us, 940 ns of overhead leaves 2060 ns of bits, which is
// 12 bytes (floor of 12.36), so the windows carry 12 bytes and a 100-byte transfer still reads back exactly.
void TestWindowOverheadShrinksWindow() {
	VhalSim::SetMs(0);
	SimSpiPsram chip(Fixture(48'000'000, 3));
	SpiFlashBus<SimSpiPsram> bus(chip);
	SpiPsram::Config config = Config(48'000'000, 3);
	config.windowOverheadNs = 940;
	SpiPsram psram(bus, config);
	PSRAM_EQ(psram.Init(), ResultStatus::ok);
	chip.ClearCounters();

	std::vector<uint8> pattern = Pattern(100);
	PSRAM_EQ(psram.Write(0x100, pattern), ResultStatus::ok);
	std::vector<uint8> read(100, 0);
	PSRAM_EQ(psram.Read(0x100, read), ResultStatus::ok);
	for (std::size_t index = 0; index < pattern.size(); index++) {
		PSRAM_EQ(read[index], pattern[index]);
	}

	PSRAM_EQ(chip.Counters().maxBytesInWindow, 12);
	PSRAM_NO_BREACH(chip);
}


// An overhead at or above tCEM leaves no bits in a window, so Init refuses the configuration before a byte is sent.
void TestWindowOverheadAboveCeRefused() {
	VhalSim::SetMs(0);
	SimSpiPsram chip(Fixture(48'000'000, 3));
	SpiFlashBus<SimSpiPsram> bus(chip);
	SpiPsram::Config config = Config(48'000'000, 3);
	config.windowOverheadNs = 3000;
	SpiPsram psram(bus, config);
	PSRAM_EQ(psram.Init(), ResultStatus::invalidParameter);
	PSRAM_EQ(chip.Counters().commands, 0);
}


// A 1000-byte write and read stay inside the page and the 24-byte window: 50 write windows and 53 read windows at 25 MHz and 8 us.
void TestLongTransfer() {
	VhalSim::SetMs(0);
	SimSpiPsram chip(Fixture(25'000'000, 8));
	SpiFlashBus<SimSpiPsram> bus(chip);
	SpiPsram psram(bus, Config(25'000'000, 8));
	PSRAM_EQ(psram.Init(), ResultStatus::ok);
	chip.ClearCounters();

	std::vector<uint8> pattern = Pattern(1000);
	PSRAM_EQ(psram.Write(0x1000, pattern), ResultStatus::ok);
	std::vector<uint8> read(1000, 0);
	PSRAM_EQ(psram.Read(0x1000, read), ResultStatus::ok);
	for (std::size_t index = 0; index < pattern.size(); index++) {
		PSRAM_EQ(read[index], pattern[index]);
	}

	PSRAM_EQ(chip.Counters().writes, 50);
	PSRAM_EQ(chip.Counters().reads, 53);
	PSRAM_EQ(chip.Counters().maxBytesInWindow, 24);
	PSRAM_NO_BREACH(chip);
}


// The last bytes of the part are addressable: 16 bytes ending exactly at the capacity.
void TestTopOfPart() {
	VhalSim::SetMs(0);
	SimSpiPsram chip(Fixture(25'000'000, 8));
	SpiFlashBus<SimSpiPsram> bus(chip);
	SpiPsram psram(bus, Config(25'000'000, 8));
	PSRAM_EQ(psram.Init(), ResultStatus::ok);
	chip.ClearCounters();

	std::vector<uint8> pattern = Pattern(16);
	uint32 top = capacityBytes - 16u;
	PSRAM_EQ(psram.Write(top, pattern), ResultStatus::ok);
	std::vector<uint8> read(16, 0);
	PSRAM_EQ(psram.Read(top, read), ResultStatus::ok);
	for (std::size_t index = 0; index < pattern.size(); index++) {
		PSRAM_EQ(read[index], pattern[index]);
	}
	PSRAM_NO_BREACH(chip);
}


// The range rules: an empty range at the capacity is ok, one byte past it is outOfRange, and an address far outside the capacity is
// refused before the bus address is formed. Before Init the calls are noInit.
void TestRanges() {
	VhalSim::SetMs(0);
	SimSpiPsram chip(Fixture(25'000'000, 8));
	SpiFlashBus<SimSpiPsram> bus(chip);
	SpiPsram psram(bus, Config(25'000'000, 8));

	std::span<uint8> empty;
	PSRAM_EQ(psram.Read(0, empty), ResultStatus::noInit);
	PSRAM_EQ(psram.Write(0, empty), ResultStatus::noInit);
	PSRAM_EQ(psram.Init(), ResultStatus::ok);

	PSRAM_EQ(psram.Read(capacityBytes, empty), ResultStatus::ok);
	PSRAM_EQ(psram.Write(capacityBytes, empty), ResultStatus::ok);
	PSRAM_EQ(psram.Read(capacityBytes + 1u, empty), ResultStatus::outOfRange);

	std::vector<uint8> one(1, 0x5A);
	std::vector<uint8> two(2, 0);
	PSRAM_EQ(psram.Read(capacityBytes - 1u, one), ResultStatus::ok);
	PSRAM_EQ(psram.Read(capacityBytes - 1u, two), ResultStatus::outOfRange);
	PSRAM_EQ(psram.Write(capacityBytes, one), ResultStatus::outOfRange);
	PSRAM_EQ(psram.Read(0xFFFFFFFFu, one), ResultStatus::outOfRange);
	PSRAM_EQ(psram.Write(0xFFFFFFFFu, one), ResultStatus::outOfRange);
	PSRAM_NO_BREACH(chip);
}


// The ID read can be repeated: Identify resets the part, reads the ID and fills the caller's identity.
void TestIdentify() {
	VhalSim::SetMs(0);
	SimSpiPsram chip(Fixture(25'000'000, 8));
	SpiFlashBus<SimSpiPsram> bus(chip);
	SpiPsram psram(bus, Config(25'000'000, 8));
	PSRAM_EQ(psram.Init(), ResultStatus::ok);
	chip.ClearCounters();

	SpiPsramIdentity identity;
	PSRAM_EQ(psram.Identify(identity), ResultStatus::ok);
	PSRAM_EQ(identity.id[0], 0x0D);
	PSRAM_EQ(identity.id[1], 0x5D);
	PSRAM_EQ(identity.id[2], 0x52);
	PSRAM_EQ(identity.id[3], 0xD2);
	PSRAM_EQ(identity.id[7], 0xBB);
	PSRAM_EQ(chip.Counters().maxBytesInWindow, 12);
	PSRAM_EQ(chip.Counters().resets, 1);
	PSRAM_EQ(chip.Counters().idReads, 1);
	PSRAM_NO_BREACH(chip);
}


// Identify reads the full eight-byte EID, so at 25 MHz and the default 3 us its 12-byte window does not fit: it is refused with
// invalidParameter and nothing reaches the bus. Init at the same clock succeeds with its seven-byte window.
void TestIdentifyRefusesFullIdAt25Default() {
	VhalSim::SetMs(0);
	SimSpiPsram chip(Fixture(25'000'000, 3));
	SpiFlashBus<SimSpiPsram> bus(chip);
	SpiPsram psram(bus, DefaultConfig(25'000'000));
	PSRAM_EQ(psram.Init(), ResultStatus::ok);
	chip.ClearCounters();

	SpiPsramIdentity identity;
	PSRAM_EQ(psram.Identify(identity), ResultStatus::invalidParameter);
	PSRAM_EQ(chip.Counters().commands, 0);
	PSRAM_EQ(psram.GetCapacity(), capacityBytes);
}


// Reset and Identify refuse the same configuration defects as Init: no part, a chip not on the bus, a zero clock and a clock above
// the part's maximum. Nothing reaches the bus.
void TestResetAndIdentifyRefusals() {
	VhalSim::SetMs(0);
	SimSpiPsram chip(Fixture(25'000'000, 8));
	SpiFlashBus<SimSpiPsram> bus(chip);
	SpiPsramIdentity identity;

	SpiPsram::Config noPart = Config(25'000'000, 8);
	noPart.part = nullptr;
	SpiPsram first(bus, noPart);
	PSRAM_EQ(first.Reset(), ResultStatus::invalidParameter);
	PSRAM_EQ(first.Identify(identity), ResultStatus::invalidParameter);

	SpiPsram::Config badChip = Config(25'000'000, 8);
	badChip.chipIndex = 1;
	SpiPsram second(bus, badChip);
	PSRAM_EQ(second.Reset(), ResultStatus::invalidParameter);
	PSRAM_EQ(second.Identify(identity), ResultStatus::invalidParameter);

	SpiPsram third(bus, Config(0, 8));
	PSRAM_EQ(third.Reset(), ResultStatus::invalidParameter);
	PSRAM_EQ(third.Identify(identity), ResultStatus::invalidParameter);

	SpiPsram fourth(bus, Config(134'000'000, 8));
	PSRAM_EQ(fourth.Reset(), ResultStatus::invalidParameter);
	PSRAM_EQ(fourth.Identify(identity), ResultStatus::invalidParameter);

	PSRAM_EQ(chip.Counters().commands, 0);
}


// The public reset sends 66h and 99h, and the part is ready for a read after it.
void TestReset() {
	VhalSim::SetMs(0);
	SimSpiPsram chip(Fixture(25'000'000, 8));
	SpiFlashBus<SimSpiPsram> bus(chip);
	SpiPsram psram(bus, Config(25'000'000, 8));
	PSRAM_EQ(psram.Init(), ResultStatus::ok);
	chip.ClearCounters();

	PSRAM_EQ(psram.Reset(), ResultStatus::ok);
	PSRAM_EQ(chip.Counters().resets, 1);
	PSRAM_NO_BREACH(chip);
}


// At 33 MHz and the default 3 us the data window is 11 bytes: 8 bytes are two write windows of 7 and 1, two read windows of 6
// and 2, while the seven-byte Init ID window is accepted by its exact bound.
void TestTcemSplitAt33() {
	VhalSim::SetMs(0);
	SimSpiPsram chip(Fixture(33'000'000, 3));
	SpiFlashBus<SimSpiPsram> bus(chip);
	SpiPsram psram(bus, Config(33'000'000, 3));
	PSRAM_EQ(psram.Init(), ResultStatus::ok);
	PSRAM_EQ(chip.Counters().maxBytesInWindow, 7);
	chip.ClearCounters();

	std::vector<uint8> pattern = Pattern(8);
	PSRAM_EQ(psram.Write(0x100, pattern), ResultStatus::ok);
	std::vector<uint8> read(8, 0);
	PSRAM_EQ(psram.Read(0x100, read), ResultStatus::ok);
	for (std::size_t index = 0; index < pattern.size(); index++) {
		PSRAM_EQ(read[index], pattern[index]);
	}

	PSRAM_EQ(chip.Counters().writes, 2);
	PSRAM_EQ(chip.Counters().reads, 2);
	PSRAM_EQ(chip.Counters().maxBytesInWindow, 11);
	PSRAM_NO_BREACH(chip);
}


// Record<T> over the PSRAM driver and its chip model, with the same body as the EEPROM chip model.
void TestRecordOverPsram() {
	VhalSim::SetMs(0);
	SimSpiPsram chip(Fixture(25'000'000, 8));
	SpiFlashBus<SimSpiPsram> bus(chip);
	SpiPsram psram(bus, Config(25'000'000, 8));
	PSRAM_EQ(psram.Init(), ResultStatus::ok);

	failureCount += RunRecordTests(psram, MemoryRange{ 4, 36 });
	PSRAM_NO_BREACH(chip);
}


// The driver sends no quad command, no wrap toggle and no slow read.
void TestCommandSet() {
	VhalSim::SetMs(0);
	SimSpiPsram chip(Fixture(25'000'000, 8));
	SpiFlashBus<SimSpiPsram> bus(chip);
	SpiPsram psram(bus, Config(25'000'000, 8));
	PSRAM_EQ(psram.Init(), ResultStatus::ok);

	std::vector<uint8> pattern = Pattern(8);
	PSRAM_EQ(psram.Write(0x10, pattern), ResultStatus::ok);
	std::vector<uint8> read(8, 0);
	PSRAM_EQ(psram.Read(0x10, read), ResultStatus::ok);

	PSRAM_EQ(chip.Counters().slowReads, 0);
	PSRAM_EQ(chip.Counters().quadCommands, 0);
	PSRAM_EQ(chip.Counters().wrapToggles, 0);
	PSRAM_EQ(chip.Counters().unknownCommands, 0);
	PSRAM_NO_BREACH(chip);
}


// The chip model on the window interface of the full-duplex bus. The bus arms, opens the window, moves the header and the data in one
// WriteReadArray, and closes the window. The model takes the header as writes and reads the data out as the chip does. The bytes after
// the header are the data clocks, and they must be 0xFF. A Read ID window has a four-byte header and a read has a five-byte one. Each
// window and each select records whether the critical section was open, so a test can check the window's mask.
class WindowChip {
private:
	SimSpiPsram& chip;


public:
	uint32 armCalls = 0;
	uint32 windowCalls = 0;
	uint32 selectsOutsideSection = 0;
	uint32 windowsOutsideSection = 0;
	uint32 dummyViolations = 0;


	explicit WindowChip(SimSpiPsram& model) : chip(model) {
	}


	void Continuous(bool enable) {
		if (enable && VhalSim::CriticalDepth() == 0) {
			selectsOutsideSection++;
		}

		chip.Continuous(enable);
	}


	// The window's chip select goes through the same counted path as Continuous, so the section check covers the window too.
	ResultStatus WriteReadWindow(uint8* transmit, uint8* receive, uint32 size) {
		Continuous(true);
		ResultStatus status = WriteReadArray(transmit, receive, size);
		Continuous(false);
		return status;
	}


	template<typename DataType>
	ResultStatus WriteArray(const DataType* buffer, uint32 size) {
		return chip.WriteArray(buffer, size);
	}


	template<typename DataType>
	ResultStatus ReadArray(DataType* buffer, uint32 size) {
		return chip.ReadArray(buffer, size);
	}


	Result<uint32> SetClock(uint32 hz) {
		return chip.SetClock(hz);
	}


	uint32 ClockHz() const {
		return chip.ClockHz();
	}


	ResultStatus ArmWriteRead(uint8* transmit, uint8* receive, uint32 size) {
		(void)transmit;
		(void)receive;
		(void)size;
		armCalls++;
		return ResultStatus::ok;
	}


	ResultStatus WriteReadArray(uint8* transmit, uint8* receive, uint32 size) {
		windowCalls++;
		if (VhalSim::CriticalDepth() == 0) {
			windowsOutsideSection++;
		}

		uint32 headerBytes = transmit[0] == 0x0B ? 5u : 4u;
		for (uint32 index = headerBytes; index < size; index++) {
			if (transmit[index] != 0xFF) {
				dummyViolations++;
			}
		}

		ResultStatus status = chip.WriteArray(transmit, headerBytes);
		if (status != ResultStatus::ok) {
			return status;
		}

		return chip.ReadArray(receive + headerBytes, size - headerBytes);
	}


	ResultStatus DisarmWriteRead() {
		return ResultStatus::ok;
	}
};


// A read is one full-duplex window per chip-select window, each inside a critical section, and the bytes are the model's.
void TestWindowIsOneFullDuplexTransfer() {
	VhalSim::SetMs(0);
	SimSpiPsram chip(Fixture(48'000'000, 3));
	WindowChip window(chip);
	SpiFlashBus<WindowChip> bus(window, true);
	SpiPsram psram(bus, Config(48'000'000, 3));
	PSRAM_EQ(psram.Init(), ResultStatus::ok);
	chip.ClearCounters();
	window.windowCalls = 0;
	window.armCalls = 0;

	std::vector<uint8> pattern = Pattern(12);
	PSRAM_EQ(psram.Write(0x100, pattern), ResultStatus::ok);
	std::vector<uint8> read(12, 0);
	PSRAM_EQ(psram.Read(0x100, read), ResultStatus::ok);
	for (std::size_t index = 0; index < pattern.size(); index++) {
		PSRAM_EQ(read[index], pattern[index]);
	}

	PSRAM_EQ(window.windowCalls, chip.Counters().reads);
	PSRAM_EQ(window.armCalls, window.windowCalls);
	PSRAM_EQ(window.dummyViolations, 0);
	PSRAM_NO_BREACH(chip);
}


// Every read window is opened inside a critical section, and the section is closed when the read returns.
void TestWindowsRunInCriticalSection() {
	VhalSim::SetMs(0);
	SimSpiPsram chip(Fixture(48'000'000, 3));
	WindowChip window(chip);
	SpiFlashBus<WindowChip> bus(window, true);
	SpiPsram psram(bus, Config(48'000'000, 3));
	PSRAM_EQ(psram.Init(), ResultStatus::ok);
	window.selectsOutsideSection = 0;
	window.windowsOutsideSection = 0;

	std::vector<uint8> read(100, 0);
	PSRAM_EQ(psram.Read(0x200, read), ResultStatus::ok);
	PSRAM_EQ(window.selectsOutsideSection, 0);
	PSRAM_EQ(window.windowsOutsideSection, 0);
	PSRAM_EQ(VhalSim::CriticalDepth(), 0);
	PSRAM_NO_BREACH(chip);
}


// Reads of 1, 11, 12, 13, 100 and 2048 bytes return the bytes the model holds, at an address inside a page, at a page edge and at
// the top of the part.
void TestReadsMatchModelAcrossSizes() {
	VhalSim::SetMs(0);
	const uint32 sizes[6] = { 1, 11, 12, 13, 100, 2048 };
	const uint32 addresses[3] = { 0x000, 0x3FF, 0x7FF000 };
	for (uint32 size : sizes) {
		for (uint32 address : addresses) {
			SimSpiPsram chip(Fixture(48'000'000, 3));
			WindowChip window(chip);
			SpiFlashBus<WindowChip> bus(window, true);
			SpiPsram psram(bus, Config(48'000'000, 3));
			PSRAM_EQ(psram.Init(), ResultStatus::ok);

			std::vector<uint8> pattern = Pattern(size);
			PSRAM_EQ(psram.Write(address, pattern), ResultStatus::ok);
			std::vector<uint8> read(size, 0);
			PSRAM_EQ(psram.Read(address, read), ResultStatus::ok);
			for (std::size_t index = 0; index < pattern.size(); index++) {
				PSRAM_EQ(read[index], pattern[index]);
			}

			PSRAM_EQ(window.dummyViolations, 0);
			PSRAM_NO_BREACH(chip);
		}
	}
}


} // namespace


int main() {
	TestWindowIsOneFullDuplexTransfer();
	TestWindowsRunInCriticalSection();
	TestReadsMatchModelAcrossSizes();
	TestInit();
	TestInitDefaultCeAt33();
	TestInitDefaultAt25();
	TestInitIdWindowBoundary();
	TestInitIdWindowAtExactBoundary();
	TestInitRefusesClock();
	TestInitSlowIdFastData();
	TestDataClockIsConfigured();
	TestSetterBusLimits();
	TestNoSetterBusAt33And34();
	TestUnknownClockBus33And34();
	TestInitRefusals();
	TestInitRefusesWrongPart();
	TestInitNoPart();
	TestReadWriteAcrossPage();
	TestLongTransfer();
	TestWindowOverheadShrinksWindow();
	TestWindowOverheadAboveCeRefused();
	TestTopOfPart();
	TestRanges();
	TestIdentify();
	TestIdentifyRefusesFullIdAt25Default();
	TestResetAndIdentifyRefusals();
	TestReset();
	TestTcemSplitAt33();
	TestRecordOverPsram();
	TestCommandSet();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestSpiPsram: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestSpiPsram: all checks passed\n");
	return 0;
}
