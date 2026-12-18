#include <VHAL.h>
#include <Stm32F1I2cSim.h>
#include <Adapter/Port/STM32/F1/I2cAdapterF1.h>
#include <cstdio>
#include <vector>


// Host tests of the F1 I2C slave, on the I2C v1 register model of shim/Stm32F1I2cSim.h. The cases follow the F4 slave cases, since
// F1 has the same I2C v1 peripheral: the own address on the wire, the write and read callbacks, the repeated START, the probe, the
// errors that end a transfer, and the hold with its release. The F1 case is the NOSTRETCH refusal (ES096 2.8.6): a slave without
// clock stretching is not set up. Each interrupt runs through IrqHandler, the vector entry the BSP calls: the direction is read
// there, before SR1.


namespace {


int failureCount = 0;

I2C_TypeDef regs;
std::vector<I2cAdapterF1::Error> errors;
std::vector<bool> addressMatches;
std::vector<uint8> received;
std::vector<bool> stops;
int endTransferCount = 0;
int completeCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestI2cSlaveF1.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestI2cSlaveF1.cpp:%d: check failed: %s (actual %llu, expected %llu)\n", line, expression, actual, expected);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)
#define EXPECT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual " == " #expected, __LINE__)


void ResetCase() {
	SimResetModel();
	regs.CR1 = 0;
	regs.CR2 = 0;
	regs.OAR1 = 0;
	regs.SR1.suppressed = 0;
	regs.SR2.suppressed = 0;
	regs.SR1 = 0;
	regs.SR2 = 0;
	errors.clear();
	addressMatches.clear();
	received.clear();
	stops.clear();
	endTransferCount = 0;
	completeCount = 0;
}


void WireCallbacks(I2cAdapterF1 &adapter) {
	adapter.onError = [](I2cAdapterF1::Error error) {
		errors.push_back(error);
	};

	adapter.onSlaveAddressMatch = [](bool isRead) {
		addressMatches.push_back(isRead);
	};

	adapter.onSlaveRead = [](uint8 data) {
		received.push_back(data);
	};

	adapter.onSlaveWrite = []() -> uint8 {
		return 0x77;
	};

	adapter.onSlaveStop = [](bool wasRead) {
		stops.push_back(wasRead);
	};

	adapter.onSlaveEndTransfer = []() {
		endTransferCount++;
	};
}


void ListenAt(I2cAdapterF1 &adapter, uint8 address) {
	I2cAdapterF1::Parameters params;
	params.speed = I2cAdapterF1::Speed::Standard;
	params.mode = I2cAdapterF1::Mode::Slave;
	params.slaveAddress = address;
	EXPECT(adapter.SetParameters(params) == ResultStatus::ok);
	EXPECT(adapter.SetSlaveListen(true) == ResultStatus::ok);
}


// One interrupt with the status flags given. SR2 keeps the direction of the last address match, as the bus leaves it.
void Interrupt(I2cAdapterF1 &adapter, uint32 sr1) {
	regs.SR1 = sr1;
	adapter.IrqHandler();
}


// The address match of a transfer: ADDR is set, and TRA is set for a read, when the master reads from the slave.
void Match(I2cAdapterF1 &adapter, bool isRead) {
	regs.SR2 = isRead ? I2C_SR2_TRA : 0U;
	Interrupt(adapter, I2C_SR1_ADDR);
}


uint32 LastWritten() {
	return simWritten.empty() ? 0xFFFFFFFFU : simWritten.back();
}


// The result of HoldSlave as the first address match callback saw it.
ResultStatus firstMatchHoldResult = ResultStatus::notSupported;


// The results of the stop and the hold that a callback makes in one match, for the case that stops and then holds.
ResultStatus stopInCallbackResult = ResultStatus::notSupported;
ResultStatus holdAfterStopResult = ResultStatus::ok;


// Holds the bus at the first address match only, so a second match in the same case is served without a hold.
void HoldFirstMatch(I2cAdapterF1 &adapter) {
	adapter.onSlaveAddressMatch = [&adapter](bool isRead) {
		addressMatches.push_back(isRead);
		if (addressMatches.size() == 1) {
			firstMatchHoldResult = adapter.HoldSlave();
		}
	};
}


I2cAdapterF1::Parameters SlaveParameters(uint8 address) {
	I2cAdapterF1::Parameters params;
	params.speed = I2cAdapterF1::Speed::Standard;
	params.mode = I2cAdapterF1::Mode::Slave;
	params.slaveAddress = address;
	return params;
}


I2cAdapterF1::Parameters MasterParameters() {
	I2cAdapterF1::Parameters params;
	params.speed = I2cAdapterF1::Speed::Standard;
	params.mode = I2cAdapterF1::Mode::Master;
	return params;
}


void TestOwnAddressIsInBitsSevenToOne() {
	ResetCase();
	I2cAdapterF1 adapter(&regs, 42000000);
	ListenAt(adapter, 0x50);

	// The 7-bit address goes to OAR1 bits 7:1, as LL_I2C_SetOwnAddress1 writes it (stm32f1xx_ll_i2c.c, LL_I2C_Init). An unshifted
	// address answers the wrong address.
	EXPECT_EQ(regs.OAR1 & 0xFEU, 0xA0U);
}


void TestSetSlaveListenArmsListen() {
	ResetCase();
	I2cAdapterF1 adapter(&regs, 42000000);
	ListenAt(adapter, 0x50);

	// The listen enables the event and error interrupts and ACK, so the next address is answered. The buffer interrupt waits for
	// the address match callback to finish (TestEventsAreEnabledAfterTheCallback), so the listen leaves it off.
	EXPECT(regs.CR2 & I2C_CR2_ITEVTEN);
	EXPECT((regs.CR2 & I2C_CR2_ITBUFEN) == 0);
	EXPECT(regs.CR2 & I2C_CR2_ITERREN);
	EXPECT(regs.CR1 & I2C_CR1_ACK);
}


// ES096 2.8.6: with NOSTRETCH the slave transmit timing is violated, so a slave without clock stretching is refused. Nothing is set
// up for it: the clock, the own address and NOSTRETCH stay as they were, and the listen cannot be armed.
void TestNoStretchSlaveIsNotSupported() {
	ResetCase();
	I2cAdapterF1 adapter(&regs, 42000000);

	I2cAdapterF1::Parameters params = SlaveParameters(0x50);
	params.clockStretching = false;
	EXPECT(adapter.SetParameters(params) == ResultStatus::notSupported);
	EXPECT((regs.CR1 & I2C_CR1_NOSTRETCH) == 0);
	EXPECT_EQ(regs.OAR1, 0);
	EXPECT_EQ(simInitClockSpeed, 0);
	EXPECT(adapter.SetSlaveListen(true) == ResultStatus::noInit);
}


void TestWriteTransactionCallbacks() {
	ResetCase();
	I2cAdapterF1 adapter(&regs, 42000000);
	WireCallbacks(adapter);
	ListenAt(adapter, 0x50);

	Match(adapter, false);
	EXPECT_EQ(addressMatches.size(), 1);
	EXPECT(addressMatches.size() == 1 && addressMatches[0] == false);
	EXPECT((regs.SR1 & I2C_SR1_ADDR) == 0);
	EXPECT_EQ(simAddressClearCount, 1);
	EXPECT(regs.CR2 & I2C_CR2_ITBUFEN);

	simRxQueue = { 0x12 };
	Interrupt(adapter, I2C_SR1_RXNE);
	EXPECT_EQ(received.size(), 1);
	EXPECT(received.size() == 1 && received[0] == 0x12);

	Interrupt(adapter, I2C_SR1_STOPF);
	EXPECT_EQ(stops.size(), 1);
	EXPECT(stops.size() == 1 && stops[0] == false);
	EXPECT_EQ(endTransferCount, 1);
	EXPECT((regs.SR1 & I2C_SR1_STOPF) == 0);
	EXPECT((regs.CR2 & I2C_CR2_ITBUFEN) == 0);
}


void TestReadTransactionCallbacks() {
	ResetCase();
	I2cAdapterF1 adapter(&regs, 42000000);
	WireCallbacks(adapter);
	ListenAt(adapter, 0x50);

	Match(adapter, true);
	EXPECT(addressMatches.size() == 1 && addressMatches[0] == true);
	EXPECT(regs.CR2 & I2C_CR2_ITBUFEN);

	Interrupt(adapter, I2C_SR1_TXE);
	EXPECT_EQ(simWritten.size(), 1);
	EXPECT(simWritten.size() == 1 && simWritten[0] == 0x77);

	Interrupt(adapter, I2C_SR1_STOPF);
	EXPECT(stops.size() == 1 && stops[0] == true);
	EXPECT_EQ(endTransferCount, 1);
}


void TestRepeatedStartOrder() {
	ResetCase();
	I2cAdapterF1 adapter(&regs, 42000000);
	WireCallbacks(adapter);
	ListenAt(adapter, 0x50);

	Match(adapter, false);

	simRxQueue = { 0x12 };
	Interrupt(adapter, I2C_SR1_RXNE);

	// The repeated START: the read match comes with no STOP before it.
	Match(adapter, true);

	Interrupt(adapter, I2C_SR1_TXE);

	Interrupt(adapter, I2C_SR1_STOPF);

	EXPECT(addressMatches.size() == 2 && addressMatches[0] == false && addressMatches[1] == true);
	EXPECT(received.size() == 1 && received[0] == 0x12);
	EXPECT_EQ(simWritten.size(), 1);
	EXPECT(stops.size() == 1 && stops[0] == true);
	EXPECT_EQ(endTransferCount, 1);
}


void TestProbeGivesMatchAndStop() {
	ResetCase();
	I2cAdapterF1 adapter(&regs, 42000000);
	WireCallbacks(adapter);
	ListenAt(adapter, 0x50);

	Match(adapter, false);
	Interrupt(adapter, I2C_SR1_STOPF);

	EXPECT(addressMatches.size() == 1 && addressMatches[0] == false);
	EXPECT(stops.size() == 1 && stops[0] == false);
	EXPECT(received.empty());
	EXPECT_EQ(endTransferCount, 1);
}


// The master's NACK after the last byte raises AF. In slave mode that is the normal end of a read: AF is cleared, no error is raised,
// and one Stop(true) and one EndTransfer run. The STOP that follows the NACK then gives no second Stop. ST's I2C_Slave_AF
// (stm32f1xx_hal_i2c.c) clears AF, flushes DR with I2C_Flush_DR and ends the transmit with no error. ST's I2C_Slave_AF also disables
// EVT, BUF and ERR and clears ACK, which ends ST's listen. This port keeps ACK, EVT and ERR on, so the next transaction is served
// without a re-arm, and it disables only BUF, the transfer's data source.
void TestMasterNackEndsReadWithoutError() {
	ResetCase();
	I2cAdapterF1 adapter(&regs, 42000000);
	WireCallbacks(adapter);
	ListenAt(adapter, 0x50);

	Match(adapter, true);
	Interrupt(adapter, I2C_SR1_TXE);
	EXPECT_EQ(simWritten.size(), 1);

	Interrupt(adapter, I2C_SR1_AF);
	EXPECT(errors.empty());
	EXPECT(stops.size() == 1 && stops[0] == true);
	EXPECT_EQ(endTransferCount, 1);
	EXPECT((regs.SR1 & I2C_SR1_AF) == 0);
	EXPECT((regs.CR2 & I2C_CR2_ITBUFEN) == 0);
	EXPECT(regs.CR2 & I2C_CR2_ITEVTEN);
	EXPECT(regs.CR2 & I2C_CR2_ITERREN);
	EXPECT(regs.CR1 & I2C_CR1_ACK);

	Interrupt(adapter, I2C_SR1_STOPF);
	EXPECT_EQ(stops.size(), 1);
	EXPECT_EQ(endTransferCount, 1);
	EXPECT(errors.empty());
	EXPECT((regs.SR1 & I2C_SR1_STOPF) == 0);
}


void TestBusErrorAbortsTransferAndServesNext() {
	ResetCase();
	I2cAdapterF1 adapter(&regs, 42000000);
	WireCallbacks(adapter);
	ListenAt(adapter, 0x50);

	Match(adapter, false);

	Interrupt(adapter, I2C_SR1_BERR);
	EXPECT(errors.size() == 1 && errors[0] == I2cAdapterF1::Error::MisplacedStartStop);
	EXPECT((regs.SR1 & I2C_SR1_BERR) == 0);
	EXPECT((regs.CR2 & I2C_CR2_ITBUFEN) == 0);

	Match(adapter, true);
	EXPECT(addressMatches.size() == 2 && addressMatches[1] == true);
}


void TestArbitrationLossAndOverrunAbort() {
	ResetCase();
	I2cAdapterF1 adapter(&regs, 42000000);
	WireCallbacks(adapter);
	ListenAt(adapter, 0x50);

	Interrupt(adapter, I2C_SR1_ARLO);
	EXPECT(errors.size() == 1 && errors[0] == I2cAdapterF1::Error::ArbitrationLost);
	EXPECT((regs.SR1 & I2C_SR1_ARLO) == 0);

	Interrupt(adapter, I2C_SR1_OVR);
	EXPECT(errors.size() == 2 && errors[1] == I2cAdapterF1::Error::OverUnderRun);
	EXPECT((regs.SR1 & I2C_SR1_OVR) == 0);
}


// The hold keeps SCL low: ADDR stays set, ITEVTEN and ITBUFEN are off, and the error interrupt stays armed. SR2 is not read after
// SR1 in the hold, so the ADDR clear sequence does not run.
void TestHoldKeepsBusStretched() {
	ResetCase();
	I2cAdapterF1 adapter(&regs, 42000000);
	HoldFirstMatch(adapter);
	ListenAt(adapter, 0x50);

	Match(adapter, false);
	EXPECT_EQ(addressMatches.size(), 1);
	EXPECT(firstMatchHoldResult == ResultStatus::ok);
	EXPECT(regs.SR1 & I2C_SR1_ADDR);
	EXPECT((regs.CR2 & (I2C_CR2_ITEVTEN | I2C_CR2_ITBUFEN)) == 0);
	EXPECT(regs.CR2 & I2C_CR2_ITERREN);
	EXPECT_EQ(simAddressClearCount, 0);
	EXPECT(adapter.SupportsSlaveHold());
}


void TestReleaseServesTheMatchAgain() {
	ResetCase();
	I2cAdapterF1 adapter(&regs, 42000000);
	HoldFirstMatch(adapter);
	ListenAt(adapter, 0x50);

	Match(adapter, false);
	EXPECT(firstMatchHoldResult == ResultStatus::ok);

	EXPECT(adapter.ReleaseSlave() == ResultStatus::ok);
	EXPECT(regs.CR2 & I2C_CR2_ITEVTEN);

	// ADDR is still set, so the re-enabled event interrupt runs the address match again for the held transfer.
	Interrupt(adapter, I2C_SR1_ADDR);
	EXPECT_EQ(addressMatches.size(), 2);
	EXPECT(addressMatches.size() == 2 && addressMatches[1] == false);
	EXPECT((regs.SR1 & I2C_SR1_ADDR) == 0);
	EXPECT(regs.CR2 & I2C_CR2_ITBUFEN);
	EXPECT_EQ(simAddressClearCount, 1);
}


// The callback holds the first two matches, and the third is served. Each ReleaseSlave runs the match again, and the callback can
// hold it again: the hold works on a replayed match too.
void TestSecondHoldAndReleaseInReplayedCallback() {
	ResetCase();
	I2cAdapterF1 adapter(&regs, 42000000);
	WireCallbacks(adapter);
	std::vector<ResultStatus> holdResults;
	adapter.onSlaveAddressMatch = [&adapter, &holdResults](bool isRead) {
		addressMatches.push_back(isRead);
		if (addressMatches.size() < 3) {
			holdResults.push_back(adapter.HoldSlave());
		}
	};
	ListenAt(adapter, 0x50);

	Match(adapter, false);
	EXPECT_EQ(addressMatches.size(), 1);
	EXPECT(adapter.ReleaseSlave() == ResultStatus::ok);

	// The first replay: the callback holds the match again, so no data interrupt is enabled.
	Interrupt(adapter, I2C_SR1_ADDR);
	EXPECT_EQ(addressMatches.size(), 2);
	EXPECT(holdResults.size() == 2 && holdResults[0] == ResultStatus::ok && holdResults[1] == ResultStatus::ok);
	EXPECT(regs.SR1 & I2C_SR1_ADDR);
	EXPECT((regs.CR2 & (I2C_CR2_ITEVTEN | I2C_CR2_ITBUFEN)) == 0);
	EXPECT_EQ(simAddressClearCount, 0);

	// The second ReleaseSlave serves the match: the third call has no hold, so the match is finished.
	EXPECT(adapter.ReleaseSlave() == ResultStatus::ok);
	Interrupt(adapter, I2C_SR1_ADDR);
	EXPECT_EQ(addressMatches.size(), 3);
	EXPECT((regs.SR1 & I2C_SR1_ADDR) == 0);
	EXPECT(regs.CR2 & I2C_CR2_ITBUFEN);
	EXPECT_EQ(simAddressClearCount, 1);

	simRxQueue = { 0x42 };
	Interrupt(adapter, I2C_SR1_RXNE);
	EXPECT(received.size() == 1 && received[0] == 0x42);
	Interrupt(adapter, I2C_SR1_STOPF);
	EXPECT(stops.size() == 1 && stops[0] == false);
	EXPECT_EQ(endTransferCount, 1);
}


void TestHoldOutsideCallbackIsBusy() {
	ResetCase();
	I2cAdapterF1 adapter(&regs, 42000000);
	ListenAt(adapter, 0x50);

	EXPECT(adapter.HoldSlave() == ResultStatus::busy);
}


// During a hold no event source is enabled, so a stray entry of the interrupt does nothing: the address match is not run again,
// TXE is not served, and SR2 is not read. ReleaseSlave then runs the match once.
void TestNoEventInterruptDuringHold() {
	ResetCase();
	I2cAdapterF1 adapter(&regs, 42000000);
	WireCallbacks(adapter);
	HoldFirstMatch(adapter);
	ListenAt(adapter, 0x50);

	Match(adapter, true);
	EXPECT(firstMatchHoldResult == ResultStatus::ok);

	Interrupt(adapter, I2C_SR1_ADDR | I2C_SR1_TXE);
	EXPECT_EQ(addressMatches.size(), 1);
	EXPECT_EQ(simWritten.size(), 0);
	EXPECT((regs.SR1 & I2C_SR1_ADDR) != 0);
	EXPECT_EQ(simAddressClearCount, 0);

	EXPECT(adapter.ReleaseSlave() == ResultStatus::ok);
	Interrupt(adapter, I2C_SR1_ADDR);
	EXPECT_EQ(addressMatches.size(), 2);
	EXPECT(regs.CR2 & I2C_CR2_ITBUFEN);
	EXPECT((regs.SR1 & I2C_SR1_ADDR) == 0);
}


// The buffer interrupt (the TXE and RXNE sources) is enabled only after the callback returns, and only when there is no hold. While
// the callback runs it is off, so no data source is live before the application has decided.
void TestEventsAreEnabledAfterTheCallback() {
	ResetCase();
	I2cAdapterF1 adapter(&regs, 42000000);
	bool bufEnabledInCallback = true;
	adapter.onSlaveAddressMatch = [&bufEnabledInCallback](bool isRead) {
		addressMatches.push_back(isRead);
		bufEnabledInCallback = (regs.CR2 & I2C_CR2_ITBUFEN) != 0;
	};
	ListenAt(adapter, 0x50);

	Match(adapter, true);
	EXPECT(!bufEnabledInCallback);
	EXPECT(regs.CR2 & I2C_CR2_ITBUFEN);
	EXPECT(regs.CR2 & I2C_CR2_ITEVTEN);
}


// An error during a hold ends the hold: ADDR is dropped and the event interrupt is re-armed, so the next fresh match is served.
void TestErrorDuringHoldEndsIt() {
	ResetCase();
	I2cAdapterF1 adapter(&regs, 42000000);
	WireCallbacks(adapter);
	HoldFirstMatch(adapter);
	ListenAt(adapter, 0x50);

	Match(adapter, false);
	EXPECT(firstMatchHoldResult == ResultStatus::ok);

	Interrupt(adapter, I2C_SR1_BERR);
	EXPECT(errors.size() == 1 && errors[0] == I2cAdapterF1::Error::MisplacedStartStop);
	EXPECT(regs.CR2 & I2C_CR2_ITEVTEN);

	EXPECT(adapter.ReleaseSlave() == ResultStatus::ok);
	EXPECT(regs.CR2 & I2C_CR2_ITEVTEN);

	Match(adapter, false);
	EXPECT_EQ(addressMatches.size(), 2);
	EXPECT((regs.SR1 & I2C_SR1_ADDR) == 0);
}


// The held match is dropped by a bus error that runs with ADDR still set in SR1. ADDR is cleared there, so the re-armed event interrupt
// does not run the match again for the aborted transfer. The next fresh match is served.
void TestErrorDuringHoldDoesNotReplayMatch() {
	ResetCase();
	I2cAdapterF1 adapter(&regs, 42000000);
	WireCallbacks(adapter);
	HoldFirstMatch(adapter);
	ListenAt(adapter, 0x50);

	Match(adapter, false);
	EXPECT(firstMatchHoldResult == ResultStatus::ok);

	uint32 clearsBefore = simAddressClearCount;
	Interrupt(adapter, I2C_SR1_ADDR | I2C_SR1_BERR);
	EXPECT(errors.size() == 1 && errors[0] == I2cAdapterF1::Error::MisplacedStartStop);
	EXPECT((regs.SR1 & I2C_SR1_ADDR) == 0);
	EXPECT_EQ(simAddressClearCount - clearsBefore, 1);
	EXPECT(regs.CR2 & I2C_CR2_ITEVTEN);

	// The interrupt that the re-armed event enable raises runs on the status the error left: nothing is pending, so no callback runs.
	Interrupt(adapter, 0);
	EXPECT_EQ(addressMatches.size(), 1);

	EXPECT(adapter.ReleaseSlave() == ResultStatus::ok);
	Match(adapter, false);
	EXPECT_EQ(addressMatches.size(), 2);
}


// An arbitration loss during a hold, with ADDR still set in SR1, ends the hold the way a bus error does: the held ADDR is cleared, the
// event interrupt is re-armed, and the match is not replayed. The next fresh match is served.
void TestArbitrationLossDuringHoldDropsMatch() {
	ResetCase();
	I2cAdapterF1 adapter(&regs, 42000000);
	WireCallbacks(adapter);
	HoldFirstMatch(adapter);
	ListenAt(adapter, 0x50);

	Match(adapter, true);
	EXPECT(firstMatchHoldResult == ResultStatus::ok);

	uint32 clearsBefore = simAddressClearCount;
	Interrupt(adapter, I2C_SR1_ADDR | I2C_SR1_ARLO);
	EXPECT(errors.size() == 1 && errors[0] == I2cAdapterF1::Error::ArbitrationLost);
	EXPECT((regs.SR1 & I2C_SR1_ADDR) == 0);
	EXPECT_EQ(simAddressClearCount - clearsBefore, 1);
	EXPECT(regs.CR2 & I2C_CR2_ITEVTEN);

	Interrupt(adapter, 0);
	EXPECT_EQ(addressMatches.size(), 1);

	EXPECT(adapter.ReleaseSlave() == ResultStatus::ok);
	Match(adapter, false);
	EXPECT_EQ(addressMatches.size(), 2);
	EXPECT(addressMatches.size() == 2 && addressMatches[1] == false);
}


// An overrun during a hold, with ADDR still set in SR1, ends the hold the same way: the held ADDR is cleared, the event interrupt is
// re-armed, and the match is not replayed. The next fresh match is served.
void TestOverrunDuringHoldDropsMatch() {
	ResetCase();
	I2cAdapterF1 adapter(&regs, 42000000);
	WireCallbacks(adapter);
	HoldFirstMatch(adapter);
	ListenAt(adapter, 0x50);

	Match(adapter, false);
	EXPECT(firstMatchHoldResult == ResultStatus::ok);

	uint32 clearsBefore = simAddressClearCount;
	Interrupt(adapter, I2C_SR1_ADDR | I2C_SR1_OVR);
	EXPECT(errors.size() == 1 && errors[0] == I2cAdapterF1::Error::OverUnderRun);
	EXPECT((regs.SR1 & I2C_SR1_ADDR) == 0);
	EXPECT_EQ(simAddressClearCount - clearsBefore, 1);
	EXPECT(regs.CR2 & I2C_CR2_ITEVTEN);

	Interrupt(adapter, 0);
	EXPECT_EQ(addressMatches.size(), 1);

	EXPECT(adapter.ReleaseSlave() == ResultStatus::ok);
	Match(adapter, false);
	EXPECT_EQ(addressMatches.size(), 2);
	EXPECT(addressMatches.size() == 2 && addressMatches[1] == false);
}


// Stopping the listen during a hold releases SCL: ADDR is cleared by the SR1 then SR2 sequence, the interrupts and ACK are off, and a
// later ReleaseSlave does nothing. ST's HAL_I2C_DisableListen_IT does not clear ADDR (stm32f1xx_hal_i2c.c), so the port does it.
void TestStopListenDuringHoldReleasesBus() {
	ResetCase();
	I2cAdapterF1 adapter(&regs, 42000000);
	HoldFirstMatch(adapter);
	ListenAt(adapter, 0x50);

	Match(adapter, false);
	EXPECT(firstMatchHoldResult == ResultStatus::ok);
	EXPECT(regs.SR1 & I2C_SR1_ADDR);

	uint32 clearsBefore = simAddressClearCount;
	EXPECT(adapter.SetSlaveListen(false) == ResultStatus::ok);
	EXPECT_EQ(simAddressClearCount - clearsBefore, 1);
	EXPECT((regs.SR1 & I2C_SR1_ADDR) == 0);
	EXPECT((regs.CR2 & (I2C_CR2_ITEVTEN | I2C_CR2_ITBUFEN | I2C_CR2_ITERREN)) == 0);
	EXPECT((regs.CR1 & I2C_CR1_ACK) == 0);

	EXPECT(adapter.ReleaseSlave() == ResultStatus::ok);
	EXPECT((regs.CR2 & I2C_CR2_ITEVTEN) == 0);
}


// A plain stop of the listen, with no hold, clears no address and leaves the transfer alone: only the interrupts and ACK go off.
void TestStopListenWithoutHoldLeavesAddressAlone() {
	ResetCase();
	I2cAdapterF1 adapter(&regs, 42000000);
	ListenAt(adapter, 0x50);

	uint32 clearsBefore = simAddressClearCount;
	EXPECT(adapter.SetSlaveListen(false) == ResultStatus::ok);
	EXPECT_EQ(simAddressClearCount - clearsBefore, 0);
	EXPECT((regs.CR2 & (I2C_CR2_ITEVTEN | I2C_CR2_ITBUFEN | I2C_CR2_ITERREN)) == 0);
	EXPECT((regs.CR1 & I2C_CR1_ACK) == 0);
}


// ReleaseSlave with no hold returns ok and leaves the event interrupt as it was.
void TestReleaseWithoutHoldDoesNothing() {
	ResetCase();
	I2cAdapterF1 adapter(&regs, 42000000);
	ListenAt(adapter, 0x50);

	EXPECT(regs.CR2 & I2C_CR2_ITEVTEN);
	EXPECT(adapter.ReleaseSlave() == ResultStatus::ok);
	EXPECT(regs.CR2 & I2C_CR2_ITEVTEN);
	EXPECT_EQ(simAddressClearCount, 0);
}


// The hold's release reads the hold flags, clears them and re-enables ITEVTEN inside one critical section, because the interrupt reads
// the same flags. The enable is seen at depth 1, and the section is closed when ReleaseSlave returns.
void TestReleaseRunsInOneCriticalSection() {
	ResetCase();
	I2cAdapterF1 adapter(&regs, 42000000);
	HoldFirstMatch(adapter);
	ListenAt(adapter, 0x50);

	Match(adapter, false);

	simLastEvtEnableDepth = -1;
	EXPECT(adapter.ReleaseSlave() == ResultStatus::ok);
	EXPECT_EQ(simLastEvtEnableDepth, 1);
	EXPECT_EQ(simCriticalDepth, 0);
}


// A held bus is not idle, so the clock and the pins are not set up while it is held.
void TestSetParametersRefusedDuringHold() {
	ResetCase();
	I2cAdapterF1 adapter(&regs, 42000000);
	HoldFirstMatch(adapter);
	ListenAt(adapter, 0x50);

	Match(adapter, false);

	I2cAdapterF1::Parameters params = SlaveParameters(0x50);
	EXPECT(adapter.SetParameters(params) == ResultStatus::busy);

	// ReleaseSlave leaves the match pending until the interrupt serves it, so the parameters wait for that interrupt too.
	EXPECT(adapter.ReleaseSlave() == ResultStatus::ok);
	Interrupt(adapter, I2C_SR1_ADDR);
	// The listen is still armed, so the parameters wait for StopSlaveListen (ruling 36).
	EXPECT(adapter.SetParameters(params) == ResultStatus::busy);
	EXPECT(adapter.StopSlaveListen() == ResultStatus::ok);
	EXPECT(adapter.SetParameters(params) == ResultStatus::ok);
}


// Between ReleaseSlave and the interrupt that replays the match, the match is still pending, so the parameters are refused as they
// are while a hold is set.
void TestSetParametersRefusedWhileReplayPending() {
	ResetCase();
	I2cAdapterF1 adapter(&regs, 42000000);
	HoldFirstMatch(adapter);
	ListenAt(adapter, 0x50);

	Match(adapter, false);
	EXPECT(adapter.ReleaseSlave() == ResultStatus::ok);

	I2cAdapterF1::Parameters params = SlaveParameters(0x50);
	EXPECT(adapter.SetParameters(params) == ResultStatus::busy);

	Interrupt(adapter, I2C_SR1_ADDR);
	EXPECT_EQ(addressMatches.size(), 2);
	// The listen is still armed, so the parameters wait for StopSlaveListen (ruling 36).
	EXPECT(adapter.SetParameters(params) == ResultStatus::busy);
	EXPECT(adapter.StopSlaveListen() == ResultStatus::ok);
	EXPECT(adapter.SetParameters(params) == ResultStatus::ok);
}


// Deinitialization ends a hold the way StopSlaveListen does: the held ADDR is cleared, so SCL is not left stretched.
void TestDeinitializationReleasesHeldAddress() {
	ResetCase();
	I2cAdapterF1 adapter(&regs, 42000000);
	HoldFirstMatch(adapter);
	ListenAt(adapter, 0x50);

	Match(adapter, false);

	uint32 clearsBefore = simAddressClearCount;
	EXPECT(adapter.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(simAddressClearCount - clearsBefore, 1);
	EXPECT(adapter.ReleaseSlave() == ResultStatus::ok);
	EXPECT((regs.CR2 & I2C_CR2_ITEVTEN) == 0);
}


// After a slave session is stopped and the parameters are set back to Master, one asynchronous write runs as the master code does.
void TestMasterModeUnchanged() {
	ResetCase();
	I2cAdapterF1 adapter(&regs, 42000000);
	WireCallbacks(adapter);
	adapter.onComplete = []() {
		completeCount++;
	};
	ListenAt(adapter, 0x50);

	Match(adapter, true);
	Interrupt(adapter, I2C_SR1_TXE);
	EXPECT(adapter.SetSlaveListen(false) == ResultStatus::ok);

	EXPECT(adapter.SetParameters(MasterParameters()) == ResultStatus::ok);

	uint8 data[1] = { 0xD0 };
	EXPECT(adapter.WriteByteArrayAsync(0x50, 0x10, 1, data, 1) == ResultStatus::ok);

	Interrupt(adapter, I2C_SR1_SB);
	EXPECT_EQ(LastWritten(), 0xA0);

	Interrupt(adapter, I2C_SR1_ADDR);
	Interrupt(adapter, I2C_SR1_TXE);
	EXPECT_EQ(LastWritten(), 0x10);

	Interrupt(adapter, I2C_SR1_TXE);
	EXPECT_EQ(LastWritten(), 0xD0);

	Interrupt(adapter, I2C_SR1_BTF);
	EXPECT_EQ(completeCount, 1);
	EXPECT(adapter.Await() == ResultStatus::ok);
}


// The master's asynchronous read after a slave session that was stopped: the register address, the repeated START, then two bytes.
// The slave's ACK, interrupt enables and clock stretching must not get in the way of the master's own setup.
void TestMasterReadAfterSlaveSession() {
	ResetCase();
	I2cAdapterF1 adapter(&regs, 42000000);
	WireCallbacks(adapter);
	adapter.onComplete = []() {
		completeCount++;
	};
	ListenAt(adapter, 0x50);

	Match(adapter, true);
	Interrupt(adapter, I2C_SR1_TXE);
	EXPECT(adapter.SetSlaveListen(false) == ResultStatus::ok);

	EXPECT(adapter.SetParameters(MasterParameters()) == ResultStatus::ok);

	uint8 out[2] = { 0, 0 };
	EXPECT(adapter.ReadByteArrayAsync(0x50, 0x10, 1, out, 2) == ResultStatus::ok);

	Interrupt(adapter, I2C_SR1_SB);
	EXPECT_EQ(LastWritten(), 0xA0);

	Interrupt(adapter, I2C_SR1_ADDR);
	Interrupt(adapter, I2C_SR1_TXE);
	EXPECT_EQ(LastWritten(), 0x10);

	// The register byte has left the shift register: a repeated START sends the device address for read.
	Interrupt(adapter, I2C_SR1_BTF);
	EXPECT_EQ(simStartCount, 2);

	Interrupt(adapter, I2C_SR1_SB);
	EXPECT_EQ(LastWritten(), 0xA1);

	Interrupt(adapter, I2C_SR1_ADDR);
	simRxQueue = { 0x11, 0x22 };
	Interrupt(adapter, I2C_SR1_BTF);
	EXPECT(out[0] == 0x11 && out[1] == 0x22);
	EXPECT_EQ(completeCount, 1);
	EXPECT(adapter.Await() == ResultStatus::ok);
}


// A listen stopped inside its own address-match callback leaves nothing armed. The stop clears the match's ADDR and disables the
// interrupts, and the port returns from the match without enabling anything. So the buffer interrupt stays off after the listen is
// armed again, until the next match's callback has returned.
void TestStopListenInsideCallbackLeavesNothingArmed() {
	ResetCase();
	I2cAdapterF1 adapter(&regs, 42000000);
	ResultStatus stopResult = ResultStatus::notSupported;
	adapter.onSlaveAddressMatch = [&adapter, &stopResult](bool isRead) {
		addressMatches.push_back(isRead);
		if (addressMatches.size() == 1) {
			stopResult = adapter.SetSlaveListen(false);
		}
	};
	ListenAt(adapter, 0x50);

	Match(adapter, false);
	EXPECT(stopResult == ResultStatus::ok);
	EXPECT_EQ(addressMatches.size(), 1);
	EXPECT((regs.CR2 & (I2C_CR2_ITEVTEN | I2C_CR2_ITBUFEN | I2C_CR2_ITERREN)) == 0);
	EXPECT((regs.CR1 & I2C_CR1_ACK) == 0);
	EXPECT((regs.SR1 & I2C_SR1_ADDR) == 0);
	EXPECT_EQ(simAddressClearCount, 1);

	// Arming the listen again enables the event interrupt only: the buffer interrupt waits for the next match's callback.
	EXPECT(adapter.SetSlaveListen(true) == ResultStatus::ok);
	EXPECT(regs.CR2 & I2C_CR2_ITEVTEN);
	EXPECT((regs.CR2 & I2C_CR2_ITBUFEN) == 0);

	Match(adapter, false);
	EXPECT_EQ(addressMatches.size(), 2);
	EXPECT(regs.CR2 & I2C_CR2_ITBUFEN);
	EXPECT((regs.SR1 & I2C_SR1_ADDR) == 0);
}


// StopSlaveListen and then HoldSlave in one callback: the stop has already ended the match, so the hold is refused with busy and no hold
// is left set. The ADDR is cleared once, and the listen stays stopped.
void TestStopListenThenHoldInsideCallbackLeavesNoHold() {
	ResetCase();
	I2cAdapterF1 adapter(&regs, 42000000);
	adapter.onSlaveAddressMatch = [&adapter](bool isRead) {
		addressMatches.push_back(isRead);
		stopInCallbackResult = adapter.SetSlaveListen(false);
		holdAfterStopResult = adapter.HoldSlave();
	};
	ListenAt(adapter, 0x50);

	Match(adapter, false);
	EXPECT(stopInCallbackResult == ResultStatus::ok);
	EXPECT(holdAfterStopResult == ResultStatus::busy);
	EXPECT_EQ(simAddressClearCount, 1);
	EXPECT((regs.SR1 & I2C_SR1_ADDR) == 0);
	EXPECT((regs.CR2 & (I2C_CR2_ITEVTEN | I2C_CR2_ITBUFEN | I2C_CR2_ITERREN)) == 0);

	// No hold is left: the parameters are accepted, and ReleaseSlave has nothing to replay.
	EXPECT(adapter.SetParameters(SlaveParameters(0x50)) == ResultStatus::ok);
	EXPECT(adapter.ReleaseSlave() == ResultStatus::ok);
	EXPECT((regs.CR2 & I2C_CR2_ITEVTEN) == 0);
	EXPECT_EQ(addressMatches.size(), 1);
}



// A GPIO for the bus recovery: SetState drives one line, and GetState reads it back, so every level follows at once.
struct FakeGpio {
	enum class Mode { Input, OpenDrain, AlternateOpenDrain };
	enum class Pull { None, Up, Down };
	enum class Speed { Low, Medium, High, VeryHigh };

	struct Parameters {
		Mode mode = Mode::Input;
		Pull pull = Pull::None;
		Speed speed = Speed::Medium;
	};

	Parameters parameters;
	bool level = true;

	ResultStatus SetParameters(Parameters value) {
		parameters = value;
		return ResultStatus::ok;
	}

	void SetState(bool state) {
		level = state;
	}

	bool GetState() {
		return level;
	}
};


// A reset with the listen armed: the reset clears the listen enables, and the listen is armed again, so the next match is served.
void TestResetKeepsListenArmed() {
	ResetCase();
	I2cAdapterF1 adapter(&regs, 42000000);
	WireCallbacks(adapter);
	ListenAt(adapter, 0x50);

	uint32 resetsBefore = simResetCount;
	EXPECT(adapter.ResetPeripheral() == ResultStatus::ok);
	EXPECT_EQ(simResetCount - resetsBefore, 1);

	EXPECT(regs.CR1 & I2C_CR1_ACK);
	EXPECT(regs.CR2 & I2C_CR2_ITEVTEN);
	EXPECT(regs.CR2 & I2C_CR2_ITERREN);
	EXPECT((regs.CR2 & I2C_CR2_ITBUFEN) == 0);

	Match(adapter, false);
	EXPECT_EQ(addressMatches.size(), 1);
	EXPECT(regs.CR2 & I2C_CR2_ITBUFEN);
	EXPECT((regs.SR1 & I2C_SR1_ADDR) == 0);
}


// A reset with the listen off: nothing is armed afterwards.
void TestResetWithListenOffStaysOff() {
	ResetCase();
	I2cAdapterF1 adapter(&regs, 42000000);
	EXPECT(adapter.SetParameters(SlaveParameters(0x50)) == ResultStatus::ok);

	EXPECT(adapter.ResetPeripheral() == ResultStatus::ok);
	EXPECT((regs.CR2 & (I2C_CR2_ITEVTEN | I2C_CR2_ITBUFEN | I2C_CR2_ITERREN)) == 0);
	EXPECT((regs.CR1 & I2C_CR1_ACK) == 0);
}


// A reset during a hold: the held ADDR is cleared, no replay runs, the listen is armed again, and the next fresh match is served.
void TestResetEndsHoldWithoutReplay() {
	ResetCase();
	I2cAdapterF1 adapter(&regs, 42000000);
	HoldFirstMatch(adapter);
	ListenAt(adapter, 0x50);

	Match(adapter, false);
	EXPECT(firstMatchHoldResult == ResultStatus::ok);

	uint32 clearsBefore = simAddressClearCount;
	EXPECT(adapter.ResetPeripheral() == ResultStatus::ok);
	EXPECT_EQ(simAddressClearCount - clearsBefore, 1);
	EXPECT((regs.SR1 & I2C_SR1_ADDR) == 0);
	EXPECT(regs.CR1 & I2C_CR1_ACK);
	EXPECT(regs.CR2 & I2C_CR2_ITEVTEN);
	EXPECT((regs.CR2 & I2C_CR2_ITBUFEN) == 0);

	// The held match is not replayed: an interrupt with nothing pending runs no callback.
	Interrupt(adapter, 0);
	EXPECT_EQ(addressMatches.size(), 1);

	Match(adapter, false);
	EXPECT_EQ(addressMatches.size(), 2);
	EXPECT(regs.CR2 & I2C_CR2_ITBUFEN);
	EXPECT(adapter.ReleaseSlave() == ResultStatus::ok);
}


// A bus recovery with the listen armed: the reset in the recovery clears the listen enables, and the listen is armed again afterwards.
void TestRecoverBusKeepsListenArmed() {
	ResetCase();
	I2cAdapterF1 adapter(&regs, 42000000);
	WireCallbacks(adapter);
	ListenAt(adapter, 0x50);

	FakeGpio scl;
	FakeGpio sda;
	uint32 resetsBefore = simResetCount;
	EXPECT(adapter.RecoverBus(scl, sda) == ResultStatus::ok);
	EXPECT_EQ(simResetCount - resetsBefore, 1);
	EXPECT(regs.CR1 & I2C_CR1_PE);

	EXPECT(regs.CR1 & I2C_CR1_ACK);
	EXPECT(regs.CR2 & I2C_CR2_ITEVTEN);
	EXPECT(regs.CR2 & I2C_CR2_ITERREN);
	EXPECT((regs.CR2 & I2C_CR2_ITBUFEN) == 0);

	Match(adapter, false);
	EXPECT_EQ(addressMatches.size(), 1);
	EXPECT(regs.CR2 & I2C_CR2_ITBUFEN);
	EXPECT((regs.SR1 & I2C_SR1_ADDR) == 0);
}


// A bus recovery during a hold: the hold ends with no replay, the listen is armed again, and the next fresh match is served.
void TestRecoverBusEndsHoldWithoutReplay() {
	ResetCase();
	I2cAdapterF1 adapter(&regs, 42000000);
	HoldFirstMatch(adapter);
	ListenAt(adapter, 0x50);

	Match(adapter, false);
	EXPECT(firstMatchHoldResult == ResultStatus::ok);

	FakeGpio scl;
	FakeGpio sda;
	uint32 clearsBefore = simAddressClearCount;
	EXPECT(adapter.RecoverBus(scl, sda) == ResultStatus::ok);
	EXPECT_EQ(simAddressClearCount - clearsBefore, 1);
	EXPECT((regs.SR1 & I2C_SR1_ADDR) == 0);
	EXPECT(regs.CR2 & I2C_CR2_ITEVTEN);
	EXPECT((regs.CR2 & I2C_CR2_ITBUFEN) == 0);

	Interrupt(adapter, 0);
	EXPECT_EQ(addressMatches.size(), 1);

	Match(adapter, false);
	EXPECT_EQ(addressMatches.size(), 2);
	EXPECT(regs.CR2 & I2C_CR2_ITBUFEN);
}



// A stop while a replay is pending: the stop clears the pending match and disables the interrupts in its own critical section. An
// event that runs after the stop finds the listen stopped, so it runs no callback and no hold, and nothing is armed.
void TestStopWithReplayPendingLeavesNothingArmed() {
	ResetCase();
	I2cAdapterF1 adapter(&regs, 42000000);
	HoldFirstMatch(adapter);
	ListenAt(adapter, 0x50);

	Match(adapter, false);
	EXPECT(firstMatchHoldResult == ResultStatus::ok);
	EXPECT(adapter.ReleaseSlave() == ResultStatus::ok);

	EXPECT(adapter.SetSlaveListen(false) == ResultStatus::ok);
	EXPECT((regs.CR2 & (I2C_CR2_ITEVTEN | I2C_CR2_ITBUFEN | I2C_CR2_ITERREN)) == 0);
	EXPECT((regs.CR1 & I2C_CR1_ACK) == 0);

	// The event runs anyway, with ADDR set: the stopped listen ignores it.
	Interrupt(adapter, I2C_SR1_ADDR);
	EXPECT_EQ(addressMatches.size(), 1);
	EXPECT((regs.CR2 & (I2C_CR2_ITEVTEN | I2C_CR2_ITBUFEN)) == 0);

	// No hold is left: the parameters are accepted, and ReleaseSlave has nothing to do.
	EXPECT(adapter.SetParameters(SlaveParameters(0x50)) == ResultStatus::ok);
	EXPECT(adapter.ReleaseSlave() == ResultStatus::ok);
}


// The direction of a read is the one the address match read, even when TRA is clear at the STOP. The model clears TRA at a STOP, so
// a stop that read TRA again would report a write.
void TestStopReportsDirectionOfTheMatch() {
	ResetCase();
	I2cAdapterF1 adapter(&regs, 42000000);
	WireCallbacks(adapter);
	ListenAt(adapter, 0x50);

	Match(adapter, true);
	Interrupt(adapter, I2C_SR1_TXE);
	EXPECT_EQ(simWritten.size(), 1);

	// TRA is clear when the STOP arrives, as the model leaves it between transfers.
	regs.SR2 = 0;
	Interrupt(adapter, I2C_SR1_STOPF);
	EXPECT(stops.size() == 1 && stops[0] == true);
	EXPECT_EQ(endTransferCount, 1);
}


// A master transfer on a slave-mode port is refused while the listen is armed, while a hold is set, and while a replay is pending. No
// start reaches the bus, so the master's interrupt path never takes the slave's interrupts.
void TestMasterStartRefusedWhileListening() {
	ResetCase();
	I2cAdapterF1 adapter(&regs, 42000000);
	ListenAt(adapter, 0x50);

	uint8 data[1] = { 0xD0 };
	uint8 out[2] = { 0, 0 };
	EXPECT(adapter.WriteByteArrayAsync(0x50, 0x10, 1, data, 1) == ResultStatus::busy);
	EXPECT(adapter.ReadByteArrayAsync(0x50, 0x10, 1, out, 2) == ResultStatus::busy);
	EXPECT(adapter.WriteByteArray(0x50, 0x10, 1, data, 1) == ResultStatus::busy);
	EXPECT(adapter.ReadByteArray(0x50, 0x10, 1, out, 2) == ResultStatus::busy);
	EXPECT(adapter.CheckDevice(0x50, 1) == ResultStatus::busy);
	EXPECT_EQ(simStartCount, 0);
	EXPECT(simWritten.empty());

	// A hold, and then a replay pending, refuse the same starts.
	ResetCase();
	I2cAdapterF1 held(&regs, 42000000);
	HoldFirstMatch(held);
	ListenAt(held, 0x50);
	Match(held, false);
	EXPECT(held.WriteByteArrayAsync(0x50, 0x10, 1, data, 1) == ResultStatus::busy);
	EXPECT(held.ReadByteArray(0x50, 0x10, 1, out, 2) == ResultStatus::busy);
	EXPECT(held.ReleaseSlave() == ResultStatus::ok);
	EXPECT(held.WriteByteArrayAsync(0x50, 0x10, 1, data, 1) == ResultStatus::busy);
	EXPECT_EQ(simStartCount, 0);
}


// An error during a replay that ReleaseSlave made pending drops the held ADDR, as an error during a hold does: no replay runs, and the
// next fresh match is served.
void TestAbortDuringReplayPendingDropsMatch() {
	ResetCase();
	I2cAdapterF1 adapter(&regs, 42000000);
	WireCallbacks(adapter);
	HoldFirstMatch(adapter);
	ListenAt(adapter, 0x50);

	Match(adapter, false);
	EXPECT(firstMatchHoldResult == ResultStatus::ok);
	EXPECT(adapter.ReleaseSlave() == ResultStatus::ok);

	uint32 clearsBefore = simAddressClearCount;
	Interrupt(adapter, I2C_SR1_ADDR | I2C_SR1_BERR);
	EXPECT(errors.size() == 1 && errors[0] == I2cAdapterF1::Error::MisplacedStartStop);
	EXPECT((regs.SR1 & I2C_SR1_ADDR) == 0);
	EXPECT_EQ(simAddressClearCount - clearsBefore, 1);
	EXPECT(regs.CR2 & I2C_CR2_ITEVTEN);

	Interrupt(adapter, 0);
	EXPECT_EQ(addressMatches.size(), 1);

	Match(adapter, false);
	EXPECT_EQ(addressMatches.size(), 2);
}



// An armed listen refuses the parameters, as a hold and a pending replay do. StopSlaveListen lets them through again.
void TestSetParametersRefusedWhileListening() {
	ResetCase();
	I2cAdapterF1 adapter(&regs, 42000000);
	ListenAt(adapter, 0x50);

	I2cAdapterF1::Parameters params = SlaveParameters(0x50);
	EXPECT(adapter.SetParameters(params) == ResultStatus::busy);

	EXPECT(adapter.StopSlaveListen() == ResultStatus::ok);
	EXPECT(adapter.SetParameters(params) == ResultStatus::ok);
}



// FastPlus is refused before the parameters are stored, so the port keeps the parameters it runs. A stored Master would make the
// listen refuse, so the listen is the check.
void TestFastPlusRefusedKeepsParameters() {
	ResetCase();
	I2cAdapterF1 adapter(&regs, 42000000);
	EXPECT(adapter.SetParameters(SlaveParameters(0x50)) == ResultStatus::ok);

	I2cAdapterF1::Parameters fastPlus = MasterParameters();
	fastPlus.speed = I2cAdapterF1::Speed::FastPlus;
	EXPECT(adapter.SetParameters(fastPlus) == ResultStatus::notSupported);
	EXPECT(adapter.StartSlaveListen() == ResultStatus::ok);
	EXPECT(adapter.SupportsSlaveHold());
}



// A port that does not listen has nothing to stop: StopSlaveListen touches no register, so a master transfer in flight keeps its
// CR1 and CR2, and it completes.
void TestStopListenDuringMasterTransferTouchesNothing() {
	ResetCase();
	I2cAdapterF1 adapter(&regs, 42000000);
	adapter.onComplete = []() {
		completeCount++;
	};
	EXPECT(adapter.SetParameters(MasterParameters()) == ResultStatus::ok);

	uint8 out[2] = { 0, 0 };
	EXPECT(adapter.ReadByteArrayAsync(0x50, 0x10, 1, out, 2) == ResultStatus::ok);
	Interrupt(adapter, I2C_SR1_SB);

	uint32 cr1Before = regs.CR1;
	uint32 cr2Before = regs.CR2;
	EXPECT(adapter.StopSlaveListen() == ResultStatus::ok);
	EXPECT_EQ(regs.CR1, cr1Before);
	EXPECT_EQ(regs.CR2, cr2Before);

	Interrupt(adapter, I2C_SR1_ADDR);
	Interrupt(adapter, I2C_SR1_TXE);
	Interrupt(adapter, I2C_SR1_BTF);
	Interrupt(adapter, I2C_SR1_SB);
	Interrupt(adapter, I2C_SR1_ADDR);
	simRxQueue = { 0x11, 0x22 };
	Interrupt(adapter, I2C_SR1_BTF);
	EXPECT(out[0] == 0x11 && out[1] == 0x22);
	EXPECT_EQ(completeCount, 1);
	EXPECT(adapter.Await() == ResultStatus::ok);
}



// A match that the interrupt raises after a reset has started would latch a hold. The event interrupt is disabled before the hold is
// cleared, so the reset pulse raises no match, and no hold is left for the next match to find. The hook models the interrupt: it
// runs the match only while ITEVTEN is set, as the hardware would.
void TestMatchAfterResetStartLatchesNoHold() {
	ResetCase();
	I2cAdapterF1 adapter(&regs, 42000000);
	HoldFirstMatch(adapter);
	ListenAt(adapter, 0x50);

	simOnReset = [&adapter]() {
		if (regs.CR2 & I2C_CR2_ITEVTEN) {
			Match(adapter, false);
		}
	};

	EXPECT(adapter.ResetPeripheral() == ResultStatus::ok);
	simOnReset = nullptr;
	EXPECT_EQ(addressMatches.size(), 0);

	// The listen serves the next match, so no hold is left from the reset. HoldFirstMatch holds this match, as it holds the first.
	Match(adapter, false);
	EXPECT_EQ(addressMatches.size(), 1);
	EXPECT(adapter.ReleaseSlave() == ResultStatus::ok);
}
}


int main() {
	TestOwnAddressIsInBitsSevenToOne();
	TestNoStretchSlaveIsNotSupported();
	TestSetSlaveListenArmsListen();
	TestWriteTransactionCallbacks();
	TestReadTransactionCallbacks();
	TestRepeatedStartOrder();
	TestProbeGivesMatchAndStop();
	TestMasterNackEndsReadWithoutError();
	TestBusErrorAbortsTransferAndServesNext();
	TestArbitrationLossAndOverrunAbort();
	TestHoldKeepsBusStretched();
	TestStopWithReplayPendingLeavesNothingArmed();
	TestStopReportsDirectionOfTheMatch();
	TestMasterStartRefusedWhileListening();
	TestAbortDuringReplayPendingDropsMatch();
	TestReleaseServesTheMatchAgain();
	TestSecondHoldAndReleaseInReplayedCallback();
	TestHoldOutsideCallbackIsBusy();
	TestNoEventInterruptDuringHold();
	TestEventsAreEnabledAfterTheCallback();
	TestErrorDuringHoldEndsIt();
	TestErrorDuringHoldDoesNotReplayMatch();
	TestArbitrationLossDuringHoldDropsMatch();
	TestOverrunDuringHoldDropsMatch();
	TestStopListenDuringHoldReleasesBus();
	TestStopListenWithoutHoldLeavesAddressAlone();
	TestReleaseWithoutHoldDoesNothing();
	TestReleaseRunsInOneCriticalSection();
	TestSetParametersRefusedDuringHold();
	TestSetParametersRefusedWhileReplayPending();
	TestDeinitializationReleasesHeldAddress();
	TestMasterModeUnchanged();
	TestMasterReadAfterSlaveSession();
	TestStopListenInsideCallbackLeavesNothingArmed();
	TestStopListenThenHoldInsideCallbackLeavesNoHold();
	TestResetKeepsListenArmed();
	TestResetWithListenOffStaysOff();
	TestResetEndsHoldWithoutReplay();
	TestRecoverBusKeepsListenArmed();
	TestRecoverBusEndsHoldWithoutReplay();
	TestSetParametersRefusedWhileListening();
	TestFastPlusRefusedKeepsParameters();
	TestStopListenDuringMasterTransferTouchesNothing();
	TestMatchAfterResetStartLatchesNoHold();

	if (failureCount != 0) {
		std::fprintf(stderr, "%d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("all F1 slave I2C checks passed\n");
	return 0;
}
