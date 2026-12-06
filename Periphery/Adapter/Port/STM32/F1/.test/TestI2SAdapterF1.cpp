#include <VHAL.h>
#include <Stm32F1I2sSim.h>
#include <Adapter/Port/STM32/F1/I2SAdapterF1.h>
#include <Adapter/Port/STM32/F1/SPIAdapterF1.h>
#include <cstdio>
#include <vector>


// Host tests of the F1 I2S adapter on the register model of shim/Stm32F1I2sSim.h, and of the sharing of the SPI block with the
// SPI adapter. The configuration words are checked bit by bit, so a refusal that writes nothing is seen as such.


namespace {


using Adapter = I2SAdapterF1;


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestI2SAdapterF1.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestI2SAdapterF1.cpp:%d: %s is %llu, expected %llu\n", line, expression, actual, expected);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)
#define EXPECT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual, __LINE__)


// The bus clock of the high-density part, the highest SYSCLK the F1 has.
constexpr uint32 maxClockHz = 72000000;


void ResetModel() {
	simSpi1 = SPI_TypeDef{};
	simSpi2 = SPI_TypeDef{};
	simSpi3 = SPI_TypeDef{};
	SimI2sResetModel();
}


// A master transmitter, Philips, 16-bit data, 48 kHz, with MCK output.
Adapter::Parameters MasterPhilips48k() {
	Adapter::Parameters parameters;
	parameters.mode = Adapter::Mode::Master;
	parameters.direction = Adapter::Direction::Tx;
	parameters.standard = Adapter::Standard::Philips;
	parameters.dataFormat = Adapter::DataFormat::B16;
	parameters.sampleRateHz = 48000;
	parameters.mclkOutput = true;
	return parameters;
}


// A slave transmitter with the given standard. A slave needs no bus clock.
Adapter::Parameters SlaveTx(Adapter::Standard standard) {
	Adapter::Parameters parameters;
	parameters.mode = Adapter::Mode::Slave;
	parameters.direction = Adapter::Direction::Tx;
	parameters.standard = standard;
	return parameters;
}


// Full duplex needs the I2Sext block, which the F1 does not have, so the direction is refused.
void TestFullDuplexIsRefused() {
	ResetModel();
	Adapter i2s(SPI2, maxClockHz);
	Adapter::Parameters parameters = MasterPhilips48k();
	parameters.direction = Adapter::Direction::TxRx;

	EXPECT(i2s.SetParameters(parameters) == ResultStatus::notSupported);
	EXPECT_EQ(simSpi2.I2SCFGR, 0);
	EXPECT(i2s.GetParameters().direction == Adapter::Direction::Tx);
}


void TestPdmIsRefused() {
	ResetModel();
	Adapter i2s(SPI2, maxClockHz);
	Adapter::Parameters parameters = MasterPhilips48k();
	parameters.standard = Adapter::Standard::PDM;

	EXPECT(i2s.SetParameters(parameters) == ResultStatus::notSupported);
	EXPECT_EQ(simSpi2.I2SCFGR, 0);
}


// The block carries two channels, so a slot count other than two is refused. Two is accepted.
void TestSlotCountIsTwoOrRefused() {
	ResetModel();
	Adapter i2s(SPI2, maxClockHz);

	Adapter::Parameters four = MasterPhilips48k();
	four.slotCount = Adapter::SlotCountOption(4);
	EXPECT(i2s.SetParameters(four) == ResultStatus::notSupported);
	EXPECT_EQ(simSpi2.I2SCFGR, 0);

	Adapter::Parameters two = MasterPhilips48k();
	two.slotCount = Adapter::SlotCountOption(2);
	EXPECT(i2s.SetParameters(two) == ResultStatus::ok);
}


// ES0340 2.12.1 and ES022 2.11.1: a master in PCM long synchronisation with 16-bit data extended to 32 bits puts WS every 16
// bits. The master refuses it. The same format as a slave, and the master with 16-bit data, are accepted.
void TestMasterPcmLongExtendedIsRefused() {
	ResetModel();
	Adapter i2s(SPI2, maxClockHz);
	Adapter::Parameters parameters = MasterPhilips48k();
	parameters.standard = Adapter::Standard::PCMLong;
	parameters.dataFormat = Adapter::DataFormat::B16Extended;

	EXPECT(i2s.SetParameters(parameters) == ResultStatus::notSupported);
	EXPECT_EQ(simSpi2.I2SCFGR, 0);

	parameters.dataFormat = Adapter::DataFormat::B16;
	EXPECT(i2s.SetParameters(parameters) == ResultStatus::ok);
	EXPECT_EQ(simSpi2.I2SCFGR & SPI_I2SCFGR_I2SSTD, LL_I2S_STANDARD_PCM_LONG & SPI_I2SCFGR_I2SSTD);
	EXPECT_EQ(simSpi2.I2SCFGR & SPI_I2SCFGR_PCMSYNC, SPI_I2SCFGR_PCMSYNC);

	Adapter slave(SPI2);
	Adapter::Parameters slaveExtended = SlaveTx(Adapter::Standard::PCMLong);
	slaveExtended.dataFormat = Adapter::DataFormat::B16Extended;
	EXPECT(slave.SetParameters(slaveExtended) == ResultStatus::ok);
}


// ES0340 2.11.1: a slave SPI3 in Philips or PCM mode gets its WS too early. Only the MSB and LSB justified modes are
// allowed on SPI3 as a slave. SPI2 as a slave is not affected by this erratum.
void TestSlaveSpi3PhilipsAndPcmAreRefused() {
	ResetModel();
	Adapter spi3(SPI3);

	EXPECT(spi3.SetParameters(SlaveTx(Adapter::Standard::Philips)) == ResultStatus::notSupported);
	EXPECT(spi3.SetParameters(SlaveTx(Adapter::Standard::PCMShort)) == ResultStatus::notSupported);
	EXPECT(spi3.SetParameters(SlaveTx(Adapter::Standard::PCMLong)) == ResultStatus::notSupported);
	EXPECT_EQ(simSpi3.I2SCFGR, 0);

	EXPECT(spi3.SetParameters(SlaveTx(Adapter::Standard::MSB)) == ResultStatus::ok);
	EXPECT(spi3.SetParameters(SlaveTx(Adapter::Standard::LSB)) == ResultStatus::ok);

	Adapter spi2(SPI2);
	EXPECT(spi2.SetParameters(SlaveTx(Adapter::Standard::Philips)) == ResultStatus::ok);
}


// The I2S block exists on SPI2 and SPI3 only, so the other instances are refused before any register is written.
void TestOtherInstanceIsRefused() {
	ResetModel();
	Adapter i2s(SPI1, maxClockHz);

	EXPECT(i2s.SetParameters(MasterPhilips48k()) == ResultStatus::notSupported);
	EXPECT_EQ(simSpi1.I2SCFGR, 0);
}


// The clock divider is round(clock / (frame bits x rate x 8)) with MCK on, here 72 MHz / 12.288 MHz = 6. The divider is 2 x
// I2SDIV + ODD, so I2SDIV is 3 and ODD is 0. The word has MCKOE set. The transmitter, I2SE and I2SMOD are set as well.
void TestMasterDividerWithMasterClock() {
	ResetModel();
	Adapter i2s(SPI2, maxClockHz);

	EXPECT(i2s.SetParameters(MasterPhilips48k()) == ResultStatus::ok);
	EXPECT_EQ(simSpi2.I2SPR, 0x203);
	EXPECT_EQ(simSpi2.I2SCFGR, SPI_I2SCFGR_I2SMOD | SPI_I2SCFGR_I2SE | SPI_I2SCFGR_I2SCFG_1);
}


// Without MCK, 48 kHz at 16-bit stereo is 32 bits per frame: 72 MHz / 1.536 MHz = 47, an odd divider. I2SDIV is 23 and ODD is set.
// The master clock output stays off.
void TestOddDividerWithoutMasterClock() {
	ResetModel();
	Adapter i2s(SPI2, maxClockHz);
	Adapter::Parameters parameters = MasterPhilips48k();
	parameters.mclkOutput = false;

	EXPECT(i2s.SetParameters(parameters) == ResultStatus::ok);
	EXPECT_EQ(simSpi2.I2SPR, 0x117);
}


// A divider below 4 or above 511 cannot be written, so the rate is refused. The stored parameters stay as they were.
void TestDividerOutOfRangeIsRefused() {
	ResetModel();
	Adapter::Parameters parameters = MasterPhilips48k();
	parameters.mclkOutput = false;

	Adapter slowClock(SPI2, 1000000);
	EXPECT(slowClock.SetParameters(parameters) == ResultStatus::invalidParameter);
	EXPECT_EQ(simSpi2.I2SPR, 0);

	Adapter fastClock(SPI2, 2000000000);
	EXPECT(fastClock.SetParameters(parameters) == ResultStatus::invalidParameter);
	EXPECT_EQ(simSpi2.I2SPR, 0);
	// The refused request is not kept: the previous set, the default 44100 Hz, is what GetParameters() reports.
	EXPECT(fastClock.GetParameters().sampleRateHz == 44100);
}


// A master needs the bus clock for its divider. Without it the configuration is not ready.
void TestMasterWithoutClockIsNotReady() {
	ResetModel();
	Adapter i2s(SPI2, 0);

	EXPECT(i2s.SetParameters(MasterPhilips48k()) == ResultStatus::notReady);
	EXPECT_EQ(simSpi2.I2SCFGR, 0);
}


// The SPI block in SPI mode is enabled, so the I2S setup is refused as busy. Nothing is written to the I2S words.
void TestSpiBlockInUseRefusesI2s() {
	ResetModel();
	simSpi2.CR1 = SPI_CR1_SPE;
	Adapter i2s(SPI2);

	EXPECT(i2s.SetParameters(SlaveTx(Adapter::Standard::Philips)) == ResultStatus::busy);
	EXPECT_EQ(simSpi2.I2SCFGR, 0);
}


// The I2S block is configured (I2SMOD set), so the SPI setup is refused as busy, and the SPI control word stays as it was.
void TestI2sBlockInUseRefusesSpi() {
	ResetModel();
	simSpi2.I2SCFGR = SPI_I2SCFGR_I2SMOD | SPI_I2SCFGR_I2SE;
	SPIAdapterF1 spi(SPI2, maxClockHz);

	EXPECT(spi.SetParameters(SPIAdapterF1::Parameters{}).IsErr());
	EXPECT_EQ(simSpi2.CR1, 0);
	EXPECT_EQ(simSpi2.I2SCFGR, SPI_I2SCFGR_I2SMOD | SPI_I2SCFGR_I2SE);
}


// A transmit that finds the transmit register full runs out its timeout and writes no word.
void TestTransmitWaitTimesOut() {
	ResetModel();
	Adapter i2s(SPI2);
	i2s.SetTimeout(20);

	uint16 word[1] = { 0x1234 };
	uint64 begin = System::GetTick();
	EXPECT(i2s.Transmit(word, 1) == ResultStatus::timeout);
	EXPECT(System::GetTick() - begin >= 20);
	EXPECT_EQ(simI2sWritten.size(), 0);
}


// The transmit register is empty, so the word goes out and the wait ends with ok.
void TestTransmitCompletesWhenFlagsAreSet() {
	ResetModel();
	simSpi2.SR = SPI_SR_TXE;
	Adapter i2s(SPI2);
	i2s.SetTimeout(20);

	uint16 word[1] = { 0x1234 };
	EXPECT(i2s.Transmit(word, 1) == ResultStatus::ok);
	EXPECT_EQ(simI2sWritten.size(), 1);
	EXPECT_EQ(simI2sWritten[0], 0x1234);
}


// The word is written, but the block stays busy after it, so the wait for the idle block runs out its timeout.
void TestTransmitWaitForIdleBlockTimesOut() {
	ResetModel();
	simSpi2.SR = SPI_SR_TXE | SPI_SR_BSY;
	Adapter i2s(SPI2);
	i2s.SetTimeout(20);

	uint16 word[1] = { 0x1234 };
	uint64 begin = System::GetTick();
	EXPECT(i2s.Transmit(word, 1) == ResultStatus::timeout);
	EXPECT(System::GetTick() - begin >= 20);
}


// An adapter set to receive. No word arrives, so the receive wait runs out its timeout.
void TestReceiveWaitTimesOut() {
	ResetModel();
	Adapter::Parameters parameters = SlaveTx(Adapter::Standard::Philips);
	parameters.direction = Adapter::Direction::Rx;
	Adapter i2s(SPI2);
	EXPECT(i2s.SetParameters(parameters) == ResultStatus::ok);
	i2s.SetTimeout(20);

	uint16 word[1] = { 0 };
	uint64 begin = System::GetTick();
	EXPECT(i2s.Receive(word, 1) == ResultStatus::timeout);
	EXPECT(System::GetTick() - begin >= 20);
}


// An asynchronous frame of four words (two frames). The transmit register empties on each interrupt. The half-way notice comes
// after the second word, and the completion after the last word, once the block is idle.
void TestAsyncTransmitSequence() {
	ResetModel();
	Adapter i2s(SPI2);
	EXPECT(i2s.SetParameters(SlaveTx(Adapter::Standard::Philips)) == ResultStatus::ok);

	std::vector<Adapter::Irq> events;
	i2s.SetOnInterrupt([&events](Adapter::Irq irqType) {
		events.push_back(irqType);
	});

	uint16 buffer[4] = { 0x0001, 0x0002, 0x0003, 0x0004 };
	EXPECT(i2s.TransmitAsync(buffer, 4) == ResultStatus::ok);
	simSpi2.SR = SPI_SR_TXE;

	for (int call = 0; call < 5; call++) {
		i2s.IrqHandler();
	}

	EXPECT_EQ(simI2sWritten.size(), 4);
	EXPECT_EQ(simI2sWritten[3], 0x0004);
	EXPECT_EQ(events.size(), 2);
	EXPECT(events.size() == 2 && events[0] == Adapter::Irq::TxHalfComplete);
	EXPECT(events.size() == 2 && events[1] == Adapter::Irq::TxComplete);
}


}


int main() {
	TestFullDuplexIsRefused();
	TestPdmIsRefused();
	TestSlotCountIsTwoOrRefused();
	TestMasterPcmLongExtendedIsRefused();
	TestSlaveSpi3PhilipsAndPcmAreRefused();
	TestOtherInstanceIsRefused();
	TestMasterDividerWithMasterClock();
	TestOddDividerWithoutMasterClock();
	TestDividerOutOfRangeIsRefused();
	TestMasterWithoutClockIsNotReady();
	TestSpiBlockInUseRefusesI2s();
	TestI2sBlockInUseRefusesSpi();
	TestTransmitWaitTimesOut();
	TestTransmitCompletesWhenFlagsAreSet();
	TestTransmitWaitForIdleBlockTimesOut();
	TestReceiveWaitTimesOut();
	TestAsyncTransmitSequence();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestI2SAdapterF1: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestI2SAdapterF1: all checks passed\n");
	return 0;
}
