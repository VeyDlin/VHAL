#include <VHAL.h>
#include <Stm32G4I2cSim.h>
#include <I2cV2TimingSpec.h>
#include <Adapter/Port/STM32/G4/I2cAdapterG4.h>
#include <cstdint>
#include <cstdio>
#include <vector>


// Host tests of the G4 I2C adapter on the shared I2C v2 core. The slave cases cover the own address that Init and the listen
// program, the write and read callbacks, STOP, the refusal of another address, and the abort on a bus error, arbitration loss
// and overrun. The master cases cover the blocking and the asynchronous transfers: the register address high byte first, the
// repeated START of a read, RELOAD for transfers over 255 bytes, NACK, timeout, the argument rules, Scan and CheckDevice, and the
// asynchronous completion, error and busy paths. The register model is in shim/Stm32G4I2cSim.h.
// The G0 test runs its own copy of the core on its own copy of the model (G0/.test/shim).


namespace {


int failureCount = 0;

I2C_TypeDef regs;
std::vector<I2cAdapterG4::Error> errors;
std::vector<bool> addressMatches;
std::vector<uint8> received;
std::vector<bool> stops;
int endTransferCount = 0;
int completeCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestI2CAdapterG4.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestI2CAdapterG4.cpp:%d: check failed: %s (actual %llu, expected %llu)\n", line, expression, actual, expected);
	}
}


#define EXPECT(condition) Expect((condition), #condition, __LINE__)
#define EXPECT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual " == " #expected, __LINE__)


void ResetCase() {
	SimResetModel();
	regs.CR1 = 0;
	regs.CR2.value = 0;
	regs.OAR1 = 0;
	regs.OAR2 = 0;
	regs.ISR = 0;
	errors.clear();
	addressMatches.clear();
	received.clear();
	stops.clear();
	endTransferCount = 0;
	completeCount = 0;
}


// The ISR value of an address match for a 7-bit address: the address in ADDCODE (bits 17 to 23), and DIR set for a read.
uint32 AddressMatchIsr(uint8 address, bool isRead) {
	return I2C_ISR_ADDR | (static_cast<uint32>(address) << I2C_ISR_ADDCODE_Pos) | (isRead ? I2C_ISR_DIR : 0U);
}


void WireCallbacks(I2cAdapterG4 &adapter) {
	adapter.onError = [](I2cAdapterG4::Error error) {
		errors.push_back(error);
	};

	adapter.onComplete = []() {
		completeCount++;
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


void ListenAt(I2cAdapterG4 &adapter, uint8 address) {
	I2cAdapterG4::Parameters params;
	params.speed = I2cAdapterG4::Speed::Standard;
	params.mode = I2cAdapterG4::Mode::Slave;
	params.slaveAddress = address;
	EXPECT(adapter.SetParameters(params) == ResultStatus::ok);
	EXPECT(adapter.SetSlaveListen(true) == ResultStatus::ok);
}


// The result of HoldSlave as the first address match callback saw it.
ResultStatus firstMatchHoldResult = ResultStatus::notSupported;


// Holds the bus at the first address match only, so a second match in the same case is served without a hold.
void HoldFirstMatch(I2cAdapterG4 &adapter) {
	adapter.onSlaveAddressMatch = [&adapter](bool isRead) {
		addressMatches.push_back(isRead);
		if (addressMatches.size() == 1) {
			firstMatchHoldResult = adapter.HoldSlave();
		}
	};
}


void TestSetSlaveListenArmsListen() {
	ResetCase();
	I2cAdapterG4 adapter(&regs, 16000000);
	I2cAdapterG4::Parameters params;
	params.speed = I2cAdapterG4::Speed::Standard;
	params.mode = I2cAdapterG4::Mode::Slave;
	params.slaveAddress = 0x50;
	EXPECT(adapter.SetParameters(params) == ResultStatus::ok);

	EXPECT(adapter.SetSlaveListen(true) == ResultStatus::ok);
	EXPECT(regs.CR1 & I2C_CR1_ADDRIE);
}


void TestHoldKeepsBusStretched() {
	ResetCase();
	I2cAdapterG4 adapter(&regs, 16000000);
	HoldFirstMatch(adapter);
	ListenAt(adapter, 0x50);

	regs.ISR = AddressMatchIsr(0x50, false);
	adapter.IrqHandler();
	EXPECT_EQ(addressMatches.size(), 1);
	EXPECT(firstMatchHoldResult == ResultStatus::ok);
	EXPECT(regs.ISR & I2C_ISR_ADDR);
	EXPECT((regs.CR1 & I2C_CR1_ADDRIE) == 0);
	EXPECT(adapter.SupportsSlaveHold());
}


void TestReleaseServesTheMatchAgain() {
	ResetCase();
	I2cAdapterG4 adapter(&regs, 16000000);
	HoldFirstMatch(adapter);
	ListenAt(adapter, 0x50);

	regs.ISR = AddressMatchIsr(0x50, false);
	adapter.IrqHandler();
	EXPECT(firstMatchHoldResult == ResultStatus::ok);

	EXPECT(adapter.ReleaseSlave() == ResultStatus::ok);
	EXPECT(regs.CR1 & I2C_CR1_ADDRIE);

	regs.ISR = AddressMatchIsr(0x50, false);
	adapter.IrqHandler();
	EXPECT_EQ(addressMatches.size(), 2);
	EXPECT(addressMatches.size() == 2 && addressMatches[1] == false);
	EXPECT((regs.ISR & I2C_ISR_ADDR) == 0);
	EXPECT(regs.CR1 & I2C_CR1_ADDRIE);
}


void TestHoldOutsideCallbackIsBusy() {
	ResetCase();
	I2cAdapterG4 adapter(&regs, 16000000);
	ListenAt(adapter, 0x50);

	EXPECT(adapter.HoldSlave() == ResultStatus::busy);
}


void TestRepeatedStartOrder() {
	ResetCase();
	I2cAdapterG4 adapter(&regs, 16000000);
	WireCallbacks(adapter);
	ListenAt(adapter, 0x50);

	regs.ISR = AddressMatchIsr(0x50, false);
	adapter.IrqHandler();

	simRxQueue = { 0x12 };
	regs.ISR = I2C_ISR_RXNE;
	adapter.IrqHandler();

	// The repeated START: the read match comes with no STOP before it.
	regs.ISR = AddressMatchIsr(0x50, true);
	adapter.IrqHandler();

	regs.ISR = I2C_ISR_TXIS;
	adapter.IrqHandler();

	regs.ISR = I2C_ISR_STOPF;
	adapter.IrqHandler();

	EXPECT(addressMatches.size() == 2 && addressMatches[0] == false && addressMatches[1] == true);
	EXPECT(received.size() == 1 && received[0] == 0x12);
	EXPECT_EQ(simWritten.size(), 1);
	EXPECT(stops.size() == 1 && stops[0] == true);
	EXPECT_EQ(endTransferCount, 1);
}


void TestProbeGivesMatchAndStop() {
	ResetCase();
	I2cAdapterG4 adapter(&regs, 16000000);
	WireCallbacks(adapter);
	ListenAt(adapter, 0x50);

	regs.ISR = AddressMatchIsr(0x50, false);
	adapter.IrqHandler();

	regs.ISR = I2C_ISR_STOPF;
	adapter.IrqHandler();

	EXPECT(addressMatches.size() == 1 && addressMatches[0] == false);
	EXPECT(stops.size() == 1 && stops[0] == false);
	EXPECT(received.empty());
	EXPECT_EQ(endTransferCount, 1);
}


// Stopping the listen while a hold is in place ends the hold: PE is cleared and set again, which releases the bus and the status
// bits, so ADDR does not stay set and a later ReleaseSlave does not re-arm the match.
void TestStopListenDuringHoldReleasesBus() {
	ResetCase();
	I2cAdapterG4 adapter(&regs, 16000000);
	HoldFirstMatch(adapter);
	ListenAt(adapter, 0x50);

	regs.ISR = AddressMatchIsr(0x50, false);
	adapter.IrqHandler();
	EXPECT(firstMatchHoldResult == ResultStatus::ok);
	EXPECT(regs.ISR & I2C_ISR_ADDR);

	uint32 disablesBefore = simPeDisableCount;
	EXPECT(adapter.SetSlaveListen(false) == ResultStatus::ok);
	EXPECT_EQ(simPeDisableCount - disablesBefore, 1);
	EXPECT(regs.CR1 & I2C_CR1_PE);
	EXPECT((regs.ISR & I2C_ISR_ADDR) == 0);

	EXPECT(adapter.ReleaseSlave() == ResultStatus::ok);
	EXPECT((regs.CR1 & I2C_CR1_ADDRIE) == 0);
}


// During a held read match the address, transmit and receive interrupts are off, and the error, NACK and STOP interrupts stay on:
// ERR is what ends a hold. A stray entry of the interrupt does nothing: the address match is not run again and TXIS is not served.
// ReleaseSlave then arms the match, and the next interrupt serves it.
void TestHoldEnablesOnlyErrorNackAndStop() {
	ResetCase();
	I2cAdapterG4 adapter(&regs, 16000000);
	WireCallbacks(adapter);
	HoldFirstMatch(adapter);
	ListenAt(adapter, 0x50);

	regs.ISR = AddressMatchIsr(0x50, true);
	adapter.IrqHandler();
	EXPECT(firstMatchHoldResult == ResultStatus::ok);
	EXPECT((regs.CR1 & I2C_CR1_TXIE) == 0);
	EXPECT((regs.CR1 & I2C_CR1_RXIE) == 0);
	EXPECT((regs.CR1 & I2C_CR1_ADDRIE) == 0);
	EXPECT((regs.CR1 & (I2C_CR1_NACKIE | I2C_CR1_ERRIE | I2C_CR1_STOPIE)) == (I2C_CR1_NACKIE | I2C_CR1_ERRIE | I2C_CR1_STOPIE));

	regs.ISR = I2C_ISR_ADDR | I2C_ISR_TXIS;
	adapter.IrqHandler();
	EXPECT_EQ(addressMatches.size(), 1);
	EXPECT_EQ(simWritten.size(), 0);
	EXPECT(regs.ISR & I2C_ISR_ADDR);

	EXPECT(adapter.ReleaseSlave() == ResultStatus::ok);
	regs.ISR = AddressMatchIsr(0x50, true);
	adapter.IrqHandler();
	EXPECT_EQ(addressMatches.size(), 2);
	EXPECT(regs.CR1 & I2C_CR1_TXIE);
	EXPECT((regs.ISR & I2C_ISR_ADDR) == 0);
}


// A bus error during a hold ends the hold: the match is armed again, so the next match is served, and ReleaseSlave is a no-op.
void TestErrorDuringHoldEndsIt() {
	ResetCase();
	I2cAdapterG4 adapter(&regs, 16000000);
	WireCallbacks(adapter);
	HoldFirstMatch(adapter);
	ListenAt(adapter, 0x50);

	regs.ISR = AddressMatchIsr(0x50, false);
	adapter.IrqHandler();
	EXPECT(firstMatchHoldResult == ResultStatus::ok);

	regs.ISR = I2C_ISR_BERR;
	adapter.IrqHandler();
	EXPECT(errors.size() == 1 && errors[0] == I2cAdapterG4::Error::MisplacedStartStop);
	EXPECT(regs.CR1 & I2C_CR1_ADDRIE);

	EXPECT(adapter.ReleaseSlave() == ResultStatus::ok);
	EXPECT(regs.CR1 & I2C_CR1_ADDRIE);

	regs.ISR = AddressMatchIsr(0x50, false);
	adapter.IrqHandler();
	EXPECT_EQ(addressMatches.size(), 2);
	EXPECT((regs.ISR & I2C_ISR_ADDR) == 0);
}


// The held match is dropped by an error: ADDR is still set when the error interrupt runs, and it must be cleared there. Otherwise
// re-arming ADDRIE fires the interrupt at once and replays the aborted match. The error ISR keeps the held match's ADDCODE, as the
// hardware does, so a replay would reach the callback.
void TestErrorDuringHoldDoesNotReplayMatch() {
	ResetCase();
	I2cAdapterG4 adapter(&regs, 16000000);
	WireCallbacks(adapter);
	HoldFirstMatch(adapter);
	ListenAt(adapter, 0x50);

	regs.ISR = AddressMatchIsr(0x50, false);
	adapter.IrqHandler();
	EXPECT(firstMatchHoldResult == ResultStatus::ok);

	regs.ISR = AddressMatchIsr(0x50, false) | I2C_ISR_BERR;
	adapter.IrqHandler();
	EXPECT(errors.size() == 1 && errors[0] == I2cAdapterG4::Error::MisplacedStartStop);
	EXPECT((regs.ISR & I2C_ISR_ADDR) == 0);
	EXPECT(regs.CR1 & I2C_CR1_ADDRIE);

	// The interrupt that the re-armed ADDRIE would raise runs on the ISR the error left: nothing is pending, so no callback runs.
	adapter.IrqHandler();
	EXPECT_EQ(addressMatches.size(), 1);

	regs.ISR = AddressMatchIsr(0x50, false);
	adapter.IrqHandler();
	EXPECT_EQ(addressMatches.size(), 2);
	EXPECT((regs.ISR & I2C_ISR_ADDR) == 0);
}


// A plain stop of the listen, with no hold, still resets PE in slave mode (ruling 46): PE is cleared and set again, so a read not yet
// taken from RXDR cannot keep SCL stretched. Master calls are refused in slave mode, so no master transfer is cut.
void TestStopListenWithoutHoldResetsPe() {
	ResetCase();
	I2cAdapterG4 adapter(&regs, 16000000);
	ListenAt(adapter, 0x50);

	uint32 disablesBefore = simPeDisableCount;
	EXPECT(adapter.SetSlaveListen(false) == ResultStatus::ok);
	EXPECT_EQ(simPeDisableCount - disablesBefore, 1);
	EXPECT(regs.CR1 & I2C_CR1_PE);
}


// A BERR in the middle of a write ends the transfer with onError. The STOPF that follows it reports nothing (ruling 35).
void TestBusErrorDuringWriteThenStopGivesErrorOnly() {
	ResetCase();
	I2cAdapterG4 adapter(&regs, 16000000);
	WireCallbacks(adapter);
	ListenAt(adapter, 0x50);

	regs.ISR = AddressMatchIsr(0x50, false);
	adapter.IrqHandler();
	simRxQueue = { 0x12 };
	regs.ISR = I2C_ISR_RXNE;
	adapter.IrqHandler();
	EXPECT_EQ(received.size(), 1);

	regs.ISR = I2C_ISR_BERR;
	adapter.IrqHandler();
	regs.ISR = I2C_ISR_STOPF;
	adapter.IrqHandler();

	EXPECT(errors.size() == 1 && errors[0] == I2cAdapterG4::Error::MisplacedStartStop);
	EXPECT(stops.empty());
	EXPECT_EQ(endTransferCount, 0);
	EXPECT_EQ(addressMatches.size(), 1);
}


// A stop from a thread in the middle of a write resets PE: the unread byte and the pending flags are cleared, so SCL is not held.
// The cut transfer gets no Stop and no EndTransfer, and no later interrupt calls a callback.
void TestStopFromThreadMidWriteResetsPe() {
	ResetCase();
	I2cAdapterG4 adapter(&regs, 16000000);
	WireCallbacks(adapter);
	ListenAt(adapter, 0x50);

	regs.ISR = AddressMatchIsr(0x50, false);
	adapter.IrqHandler();
	simRxQueue = { 0x12 };
	regs.ISR = I2C_ISR_RXNE;
	adapter.IrqHandler();

	uint32 disablesBefore = simPeDisableCount;
	EXPECT(adapter.SetSlaveListen(false) == ResultStatus::ok);
	EXPECT_EQ(simPeDisableCount - disablesBefore, 1);
	EXPECT(regs.CR1 & I2C_CR1_PE);

	simRxQueue = { 0x34 };
	regs.ISR = I2C_ISR_RXNE;
	adapter.IrqHandler();
	regs.ISR = I2C_ISR_STOPF;
	adapter.IrqHandler();

	EXPECT_EQ(received.size(), 1);
	EXPECT(stops.empty());
	EXPECT_EQ(endTransferCount, 0);
	EXPECT_EQ(addressMatches.size(), 1);
}


// With clock stretching off a hold is refused: SupportsSlaveHold is false, HoldSlave returns notSupported, and the match is
// finished as usual.
void TestHoldWithoutStretchingIsNotSupported() {
	ResetCase();
	I2cAdapterG4 adapter(&regs, 16000000);
	adapter.onSlaveAddressMatch = [&adapter](bool isRead) {
		addressMatches.push_back(isRead);
		firstMatchHoldResult = adapter.HoldSlave();
	};

	I2cAdapterG4::Parameters params;
	params.speed = I2cAdapterG4::Speed::Standard;
	params.mode = I2cAdapterG4::Mode::Slave;
	params.slaveAddress = 0x50;
	params.clockStretching = false;
	EXPECT(adapter.SetParameters(params) == ResultStatus::ok);
	EXPECT(adapter.SetSlaveListen(true) == ResultStatus::ok);
	EXPECT(!adapter.SupportsSlaveHold());

	regs.ISR = AddressMatchIsr(0x50, false);
	adapter.IrqHandler();
	EXPECT(firstMatchHoldResult == ResultStatus::notSupported);
	EXPECT_EQ(addressMatches.size(), 1);
	EXPECT((regs.ISR & I2C_ISR_ADDR) == 0);
	EXPECT(regs.CR1 & I2C_CR1_RXIE);
}


// A port with no hold (clock stretching off) returns notSupported from HoldSlave outside the callback too, not busy.
void TestHoldOutsideCallbackWithoutStretchingIsNotSupported() {
	ResetCase();
	I2cAdapterG4 adapter(&regs, 16000000);
	I2cAdapterG4::Parameters params;
	params.speed = I2cAdapterG4::Speed::Standard;
	params.mode = I2cAdapterG4::Mode::Slave;
	params.slaveAddress = 0x50;
	params.clockStretching = false;
	EXPECT(adapter.SetParameters(params) == ResultStatus::ok);
	EXPECT(adapter.SetSlaveListen(true) == ResultStatus::ok);

	EXPECT(adapter.HoldSlave() == ResultStatus::notSupported);
}


// ReleaseSlave with no hold returns ok and leaves the match interrupt as it was.
void TestReleaseWithoutHoldDoesNothing() {
	ResetCase();
	I2cAdapterG4 adapter(&regs, 16000000);
	ListenAt(adapter, 0x50);

	EXPECT(regs.CR1 & I2C_CR1_ADDRIE);
	EXPECT(adapter.ReleaseSlave() == ResultStatus::ok);
	EXPECT(regs.CR1 & I2C_CR1_ADDRIE);
}


// LL_I2C_Init ends by enabling the peripheral (stm32g4xx_ll_i2c.c, LL_I2C_Init, "Enable the selected I2Cx Peripheral"), so a
// configured adapter has PE set.
void TestInitEnablesPeAsLlInitDoes() {
	ResetCase();
	I2cAdapterG4 adapter(&regs, 16000000);
	ListenAt(adapter, 0x50);

	EXPECT(regs.CR1 & I2C_CR1_PE);
}


// The PE reset reads PE back after the clear and sets it only once the read shows 0. On the chip one read is enough.
void TestStopListenReadsPeBackBeforeSetting() {
	ResetCase();
	I2cAdapterG4 adapter(&regs, 16000000);
	HoldFirstMatch(adapter);
	ListenAt(adapter, 0x50);

	regs.ISR = AddressMatchIsr(0x50, false);
	adapter.IrqHandler();
	EXPECT(firstMatchHoldResult == ResultStatus::ok);

	uint32 readBacksBefore = simPeReadBacks;
	EXPECT(adapter.SetSlaveListen(false) == ResultStatus::ok);
	EXPECT_EQ(simPeReadBacks - readBacksBefore, 1);
	EXPECT(regs.CR1 & I2C_CR1_PE);
}


// A PE that stays set after the clear must not hang the stop: the read-back is bounded, and the stop reports error.
void TestStopListenWithStuckPeIsBounded() {
	ResetCase();
	I2cAdapterG4 adapter(&regs, 16000000);
	HoldFirstMatch(adapter);
	ListenAt(adapter, 0x50);

	regs.ISR = AddressMatchIsr(0x50, false);
	adapter.IrqHandler();
	EXPECT(firstMatchHoldResult == ResultStatus::ok);

	simPeStuck = true;
	uint32 readBacksBefore = simPeReadBacks;
	EXPECT(adapter.SetSlaveListen(false) == ResultStatus::error);
	EXPECT_EQ(simPeReadBacks - readBacksBefore, 8);
	EXPECT(adapter.ReleaseSlave() == ResultStatus::ok);
	EXPECT((regs.CR1 & I2C_CR1_ADDRIE) == 0);
}


I2cAdapterG4::Parameters MasterParameters() {
	I2cAdapterG4::Parameters params;
	params.speed = I2cAdapterG4::Speed::Standard;
	params.mode = I2cAdapterG4::Mode::Master;
	return params;
}


// A stop of a port that is not listening touches nothing and returns ok.
void TestStopWhenNotListeningTouchesNothing() {
	ResetCase();
	I2cAdapterG4 adapter(&regs, 16000000);
	I2cAdapterG4::Parameters params = MasterParameters();
	params.mode = I2cAdapterG4::Mode::Slave;
	params.slaveAddress = 0x50;
	EXPECT(adapter.SetParameters(params) == ResultStatus::ok);

	uint32 cr1Before = regs.CR1;
	uint32 disablesBefore = simPeDisableCount;
	EXPECT(adapter.SetSlaveListen(false) == ResultStatus::ok);
	EXPECT_EQ(regs.CR1, cr1Before);
	EXPECT_EQ(simPeDisableCount - disablesBefore, 0);
}


// A master call on a port in slave mode is refused with busy and writes no register: the master path would otherwise run on the
// slave's interrupt flags.
void TestMasterCallsRefusedInSlaveMode() {
	ResetCase();
	I2cAdapterG4 adapter(&regs, 16000000);
	ListenAt(adapter, 0x50);
	simCr2Writes.clear();
	simWritten.clear();
	uint32 cr1Before = regs.CR1;
	uint32 cr2Before = regs.CR2.value;
	uint8 data[2] = { 0x55, 0x66 };
	uint8 readData[2] = { 0, 0 };
	uint8 list[1] = { 0 };

	EXPECT(adapter.WriteByteArray(0x50, 0x10, 1, data, 2) == ResultStatus::busy);
	EXPECT(adapter.ReadByteArray(0x50, 0x10, 1, readData, 2) == ResultStatus::busy);
	EXPECT(adapter.WriteByteArrayAsync(0x50, 0x10, 1, data, 2) == ResultStatus::busy);
	EXPECT(adapter.ReadByteArrayAsync(0x50, 0x10, 1, readData, 2) == ResultStatus::busy);
	EXPECT(adapter.CheckDevice(0x50, 1) == ResultStatus::busy);
	EXPECT(adapter.CheckDeviceAsync(0x50, 1) == ResultStatus::busy);
	Result<uint8> scan = adapter.Scan(list, 1);
	EXPECT(scan.IsErr() && scan.Error() == ResultStatus::busy);
	Result<uint8> scanAsync = adapter.ScanAsync(list, 1);
	EXPECT(scanAsync.IsErr() && scanAsync.Error() == ResultStatus::busy);

	EXPECT_EQ(regs.CR1, cr1Before);
	EXPECT_EQ(regs.CR2.value, cr2Before);
	EXPECT(simCr2Writes.empty());
	EXPECT(simWritten.empty());
}


// SetParameters is refused with busy while the listen is armed, and it is accepted once the listen has stopped.
void TestSetParametersBusyWhileListening() {
	ResetCase();
	I2cAdapterG4 adapter(&regs, 16000000);
	ListenAt(adapter, 0x50);

	EXPECT(adapter.SetParameters(MasterParameters()) == ResultStatus::busy);
	EXPECT(adapter.SetSlaveListen(false) == ResultStatus::ok);
	EXPECT(adapter.SetParameters(MasterParameters()) == ResultStatus::ok);
}


// SetParameters is refused with busy while a hold is pending, and the held match stays held.
void TestSetParametersBusyWhileHoldIsPending() {
	ResetCase();
	I2cAdapterG4 adapter(&regs, 16000000);
	HoldFirstMatch(adapter);
	ListenAt(adapter, 0x50);

	regs.ISR = AddressMatchIsr(0x50, false);
	adapter.IrqHandler();
	EXPECT(firstMatchHoldResult == ResultStatus::ok);

	EXPECT(adapter.SetParameters(MasterParameters()) == ResultStatus::busy);
	EXPECT(regs.ISR & I2C_ISR_ADDR);
	EXPECT(adapter.SetSlaveListen(false) == ResultStatus::ok);
	EXPECT(adapter.SetParameters(MasterParameters()) == ResultStatus::ok);
}


// SetParameters is refused with busy while a replay is pending: after ReleaseSlave the match is armed to run again.
void TestSetParametersBusyWhileReplayIsPending() {
	ResetCase();
	I2cAdapterG4 adapter(&regs, 16000000);
	HoldFirstMatch(adapter);
	ListenAt(adapter, 0x50);

	regs.ISR = AddressMatchIsr(0x50, false);
	adapter.IrqHandler();
	EXPECT(firstMatchHoldResult == ResultStatus::ok);
	EXPECT(adapter.ReleaseSlave() == ResultStatus::ok);
	EXPECT(regs.CR1 & I2C_CR1_ADDRIE);

	EXPECT(adapter.SetParameters(MasterParameters()) == ResultStatus::busy);
	EXPECT(adapter.SetSlaveListen(false) == ResultStatus::ok);
	EXPECT(adapter.SetParameters(MasterParameters()) == ResultStatus::ok);
}


// A stop inside the address-match callback leaves nothing armed: the match step enables nothing after the callback, and no later
// interrupt calls a callback.
void TestStopInsideMatchLeavesNothingArmed() {
	ResetCase();
	I2cAdapterG4 adapter(&regs, 16000000);
	WireCallbacks(adapter);
	adapter.onSlaveAddressMatch = [&adapter](bool isRead) {
		addressMatches.push_back(isRead);
		adapter.SetSlaveListen(false);
	};
	ListenAt(adapter, 0x50);

	uint32 disablesBefore = simPeDisableCount;
	regs.ISR = AddressMatchIsr(0x50, false);
	adapter.IrqHandler();
	EXPECT_EQ(simPeDisableCount - disablesBefore, 1);
	EXPECT(regs.CR1 & I2C_CR1_PE);
	EXPECT_EQ(addressMatches.size(), 1);
	EXPECT((regs.CR1 & (I2C_CR1_ADDRIE | I2C_CR1_TXIE | I2C_CR1_RXIE)) == 0);
	EXPECT((regs.ISR & I2C_ISR_ADDR) == 0);

	simRxQueue = { 0x12 };
	regs.ISR = I2C_ISR_RXNE;
	adapter.IrqHandler();
	regs.ISR = I2C_ISR_STOPF;
	adapter.IrqHandler();
	EXPECT(received.empty());
	EXPECT(stops.empty());
	EXPECT_EQ(endTransferCount, 0);
}


// A stop inside the callback of a held match ends the hold, and ReleaseSlave afterwards arms nothing.
void TestStopInsideHeldMatchLeavesNothingArmed() {
	ResetCase();
	I2cAdapterG4 adapter(&regs, 16000000);
	WireCallbacks(adapter);
	adapter.onSlaveAddressMatch = [&adapter](bool isRead) {
		addressMatches.push_back(isRead);
		firstMatchHoldResult = adapter.HoldSlave();
		adapter.SetSlaveListen(false);
	};
	ListenAt(adapter, 0x50);

	regs.ISR = AddressMatchIsr(0x50, true);
	adapter.IrqHandler();
	EXPECT(firstMatchHoldResult == ResultStatus::ok);
	EXPECT_EQ(addressMatches.size(), 1);
	EXPECT((regs.CR1 & (I2C_CR1_ADDRIE | I2C_CR1_TXIE | I2C_CR1_RXIE)) == 0);
	EXPECT((regs.ISR & I2C_ISR_ADDR) == 0);

	EXPECT(adapter.ReleaseSlave() == ResultStatus::ok);
	EXPECT((regs.CR1 & I2C_CR1_ADDRIE) == 0);
	regs.ISR = I2C_ISR_TXIS;
	adapter.IrqHandler();
	regs.ISR = I2C_ISR_STOPF;
	adapter.IrqHandler();
	EXPECT_EQ(addressMatches.size(), 1);
	EXPECT(stops.empty());
	EXPECT_EQ(simWritten.size(), 0);
}


void MasterAt(I2cAdapterG4 &adapter) {
	I2cAdapterG4::Parameters params;
	params.speed = I2cAdapterG4::Speed::Standard;
	params.mode = I2cAdapterG4::Mode::Master;
	EXPECT(adapter.SetParameters(params) == ResultStatus::ok);

	// The initialisation writes CR2 once (the auto-end mode). The transfer checks see only the writes of the transfer.
	simCr2Writes.clear();
}


bool SameWire(const std::vector<uint32> &expected) {
	if (simWritten.size() != expected.size()) {
		return false;
	}
	for (size_t i = 0; i < expected.size(); i++) {
		if (simWritten[i] != expected[i]) {
			return false;
		}
	}
	return true;
}


uint32 NBytesOf(uint32 cr2) {
	return (cr2 & I2C_CR2_NBYTES_Msk) >> I2C_CR2_NBYTES_Pos;
}


int CountStarts() {
	int count = 0;
	for (uint32 cr2 : simCr2Writes) {
		if (cr2 & I2C_CR2_START) {
			count++;
		}
	}
	return count;
}


int CountStops() {
	int count = 0;
	for (uint32 cr2 : simCr2Writes) {
		if (cr2 & I2C_CR2_STOP) {
			count++;
		}
	}
	return count;
}


void TestOwnAddressIsInBitsSevenToOne() {
	ResetCase();
	I2cAdapterG4 adapter(&regs, 16000000);
	ListenAt(adapter, 0x50);

	// The 7-bit address goes to OA1 (bits 7:1), and OA1EN enables it.
	EXPECT_EQ(simInitOwnAddress1, 0xA0);
	EXPECT_EQ(regs.OAR1 & I2C_OAR1_OA1, 0xA0);
	EXPECT(regs.OAR1 & I2C_OAR1_OA1EN);
}


void TestWriteTransactionCallbacks() {
	ResetCase();
	I2cAdapterG4 adapter(&regs, 16000000);
	WireCallbacks(adapter);
	ListenAt(adapter, 0x50);

	regs.ISR = AddressMatchIsr(0x50, false);
	adapter.IrqHandler();
	EXPECT(addressMatches.size() == 1 && addressMatches[0] == false);
	EXPECT((regs.ISR & I2C_ISR_ADDR) == 0);
	EXPECT(regs.CR1 & I2C_CR1_RXIE);
	EXPECT((regs.CR1 & I2C_CR1_TXIE) == 0);

	simRxQueue = { 0x12 };
	regs.ISR = I2C_ISR_RXNE;
	adapter.IrqHandler();
	EXPECT(received.size() == 1 && received[0] == 0x12);

	regs.ISR = I2C_ISR_STOPF;
	adapter.IrqHandler();
	EXPECT(stops.size() == 1 && stops[0] == false);
	EXPECT_EQ(endTransferCount, 1);
	EXPECT((regs.ISR & I2C_ISR_STOPF) == 0);
}


void TestReadTransactionCallbacks() {
	ResetCase();
	I2cAdapterG4 adapter(&regs, 16000000);
	WireCallbacks(adapter);
	ListenAt(adapter, 0x50);

	regs.ISR = AddressMatchIsr(0x50, true);
	adapter.IrqHandler();
	EXPECT(addressMatches.size() == 1 && addressMatches[0] == true);
	EXPECT(regs.CR1 & I2C_CR1_TXIE);
	EXPECT((regs.CR1 & I2C_CR1_RXIE) == 0);

	regs.ISR = I2C_ISR_TXIS;
	adapter.IrqHandler();
	EXPECT(SameWire({ 0x77 }));

	regs.ISR = I2C_ISR_STOPF;
	adapter.IrqHandler();
	EXPECT(stops.size() == 1 && stops[0] == true);
	EXPECT_EQ(endTransferCount, 1);
}


void TestAddressForAnotherDeviceIsRefused() {
	ResetCase();
	I2cAdapterG4 adapter(&regs, 16000000);
	WireCallbacks(adapter);
	ListenAt(adapter, 0x50);

	regs.ISR = AddressMatchIsr(0x51, false);
	adapter.IrqHandler();
	EXPECT(errors.size() == 1 && errors[0] == I2cAdapterG4::Error::SlaveAddressMatch);
	EXPECT(addressMatches.empty());
	EXPECT((regs.ISR & I2C_ISR_ADDR) == 0);
}


void TestBusErrorAbortsTransferAndServesNext() {
	ResetCase();
	I2cAdapterG4 adapter(&regs, 16000000);
	WireCallbacks(adapter);
	ListenAt(adapter, 0x50);

	regs.ISR = AddressMatchIsr(0x50, false);
	adapter.IrqHandler();

	regs.ISR = I2C_ISR_BERR;
	adapter.IrqHandler();
	EXPECT(errors.size() == 1 && errors[0] == I2cAdapterG4::Error::MisplacedStartStop);
	EXPECT((regs.ISR & I2C_ISR_BERR) == 0);
	EXPECT((regs.CR1 & (I2C_CR1_TXIE | I2C_CR1_RXIE)) == 0);

	regs.ISR = AddressMatchIsr(0x50, true);
	adapter.IrqHandler();
	EXPECT(addressMatches.size() == 2 && addressMatches[1] == true);
}


void TestArbitrationLossAndOverrunAbort() {
	ResetCase();
	I2cAdapterG4 adapter(&regs, 16000000);
	WireCallbacks(adapter);
	ListenAt(adapter, 0x50);

	regs.ISR = I2C_ISR_ARLO;
	adapter.IrqHandler();
	EXPECT(errors.size() == 1 && errors[0] == I2cAdapterG4::Error::ArbitrationLost);
	EXPECT((regs.ISR & I2C_ISR_ARLO) == 0);

	regs.ISR = I2C_ISR_OVR;
	adapter.IrqHandler();
	EXPECT(errors.size() == 2 && errors[1] == I2cAdapterG4::Error::OverUnderRun);
	EXPECT((regs.ISR & I2C_ISR_OVR) == 0);
}


void TestBlockingWriteWithOneByteRegister() {
	ResetCase();
	simMasterAuto = true;
	simAckDevices = { 0x50 };
	I2cAdapterG4 adapter(&regs, 16000000);
	WireCallbacks(adapter);
	MasterAt(adapter);

	uint8 data[3] = { 1, 2, 3 };
	EXPECT(adapter.WriteByteArray(0x50, 0x10, 1, data, 3) == ResultStatus::ok);
	EXPECT(SameWire({ 0x10, 1, 2, 3 }));
	EXPECT_EQ(simCr2Writes.size(), 1);
	EXPECT((simCr2Writes[0] & I2C_CR2_SADD_Msk) == 0xA0);
	EXPECT(simCr2Writes[0] & I2C_CR2_START);
	EXPECT((simCr2Writes[0] & I2C_CR2_RD_WRN) == 0);
	EXPECT_EQ(NBytesOf(simCr2Writes[0]), 4);
	EXPECT(simCr2Writes[0] & I2C_CR2_AUTOEND);
}


void TestBlockingReadWithTwoByteRegisterRepeatsStart() {
	ResetCase();
	simMasterAuto = true;
	simAckDevices = { 0x50 };
	simRxQueue = { 0x11, 0x22 };
	I2cAdapterG4 adapter(&regs, 16000000);
	WireCallbacks(adapter);
	MasterAt(adapter);

	uint8 out[2] = { 0, 0 };
	EXPECT(adapter.ReadByteArray(0x50, 0x1234, 2, out, 2) == ResultStatus::ok);
	EXPECT(out[0] == 0x11 && out[1] == 0x22);

	// The register address goes out high byte first, in the write phase of the read.
	EXPECT(SameWire({ 0x12, 0x34 }));
	EXPECT_EQ(simCr2Writes.size(), 2);
	EXPECT((simCr2Writes[0] & I2C_CR2_RD_WRN) == 0);
	EXPECT(simCr2Writes[0] & I2C_CR2_START);
	EXPECT_EQ(NBytesOf(simCr2Writes[0]), 2);
	EXPECT((simCr2Writes[0] & I2C_CR2_AUTOEND) == 0);
	EXPECT(simCr2Writes[1] & I2C_CR2_RD_WRN);
	EXPECT(simCr2Writes[1] & I2C_CR2_START);
	EXPECT_EQ(NBytesOf(simCr2Writes[1]), 2);
	EXPECT(simCr2Writes[1] & I2C_CR2_AUTOEND);
}


void TestWriteLongerThan255UsesReload() {
	ResetCase();
	simMasterAuto = true;
	simAckDevices = { 0x50 };
	I2cAdapterG4 adapter(&regs, 16000000);
	WireCallbacks(adapter);
	MasterAt(adapter);

	static uint8 data[600];
	for (uint32 i = 0; i < 600; i++) {
		data[i] = static_cast<uint8>(i);
	}

	// One register byte and 600 data bytes: 255, 255 and 91 bytes per chunk.
	EXPECT(adapter.WriteByteArray(0x50, 0x05, 1, data, 600) == ResultStatus::ok);
	EXPECT_EQ(simWritten.size(), 601);
	EXPECT(simWritten.size() == 601 && simWritten[0] == 0x05);
	bool same = simWritten.size() == 601;
	for (uint32 i = 0; same && i < 600; i++) {
		same = simWritten[i + 1] == data[i];
	}
	EXPECT(same);

	EXPECT_EQ(simCr2Writes.size(), 3);
	EXPECT_EQ(NBytesOf(simCr2Writes[0]), 255);
	EXPECT(simCr2Writes[0] & I2C_CR2_RELOAD);
	EXPECT((simCr2Writes[0] & I2C_CR2_AUTOEND) == 0);
	EXPECT_EQ(NBytesOf(simCr2Writes[1]), 255);
	EXPECT(simCr2Writes[1] & I2C_CR2_RELOAD);
	EXPECT((simCr2Writes[1] & I2C_CR2_START) == 0);
	EXPECT_EQ(NBytesOf(simCr2Writes[2]), 91);
	EXPECT((simCr2Writes[2] & I2C_CR2_RELOAD) == 0);
	EXPECT(simCr2Writes[2] & I2C_CR2_AUTOEND);
}


void TestReadLongerThan255UsesReload() {
	ResetCase();
	simMasterAuto = true;
	simAckDevices = { 0x50 };
	for (uint32 i = 0; i < 600; i++) {
		simRxQueue.push_back(static_cast<uint8>(i * 3));
	}
	I2cAdapterG4 adapter(&regs, 16000000);
	WireCallbacks(adapter);
	MasterAt(adapter);

	static uint8 out[600];
	EXPECT(adapter.ReadByteArray(0x50, 0, 0, out, 600) == ResultStatus::ok);
	bool same = true;
	for (uint32 i = 0; i < 600; i++) {
		same = same && out[i] == static_cast<uint8>(i * 3);
	}
	EXPECT(same);

	EXPECT_EQ(simCr2Writes.size(), 3);
	EXPECT(simCr2Writes[0] & I2C_CR2_RD_WRN);
	EXPECT_EQ(NBytesOf(simCr2Writes[0]), 255);
	EXPECT(simCr2Writes[0] & I2C_CR2_RELOAD);
	EXPECT_EQ(NBytesOf(simCr2Writes[1]), 255);
	EXPECT(simCr2Writes[1] & I2C_CR2_RELOAD);
	EXPECT_EQ(NBytesOf(simCr2Writes[2]), 90);
	EXPECT(simCr2Writes[2] & I2C_CR2_AUTOEND);
}


void TestBlockingNackEndsWithStopAndReturnsError() {
	ResetCase();
	simMasterAuto = true;
	I2cAdapterG4 adapter(&regs, 16000000);
	WireCallbacks(adapter);
	MasterAt(adapter);

	uint8 data[1] = { 1 };
	EXPECT(adapter.WriteByteArray(0x50, 0x10, 1, data, 1) == ResultStatus::error);
	EXPECT(simWritten.empty());
	// The controller sends the STOP after the NACK by itself: no CR2.STOP is written, and the STOPF flag is cleared by the adapter.
	EXPECT_EQ(simNackStops, 1);
	EXPECT_EQ(CountStops(), 0);
	EXPECT((regs.ISR & (I2C_ISR_STOPF | I2C_ISR_NACKF)) == 0);
	// The blocking calls do not report through onError, as on the F4 port.
	EXPECT(errors.empty());
}


void TestBlockingTimeoutWithoutDevice() {
	ResetCase();
	I2cAdapterG4 adapter(&regs, 16000000);
	MasterAt(adapter);
	adapter.SetTimeout(5);

	uint8 data[1] = { 1 };
	EXPECT(adapter.WriteByteArray(0x50, 0x10, 1, data, 1) == ResultStatus::timeout);
}


void TestArgumentRulesAreRefusedBeforeTheBus() {
	ResetCase();
	simMasterAuto = true;
	simAckDevices = { 0x50 };
	I2cAdapterG4 adapter(&regs, 16000000);
	MasterAt(adapter);

	uint8 data[1] = { 1 };
	EXPECT(adapter.WriteByteArray(0x50, 0, 3, data, 1) == ResultStatus::invalidParameter);
	EXPECT(adapter.WriteByteArray(0x80, 0, 1, data, 1) == ResultStatus::invalidParameter);
	EXPECT(adapter.WriteByteArray(0x50, 0, 0, data, 0) == ResultStatus::invalidParameter);
	EXPECT(adapter.ReadByteArray(0x50, 0, 1, data, 0) == ResultStatus::invalidParameter);
	EXPECT(adapter.ReadByteArray(0x50, 0, 4, data, 1) == ResultStatus::invalidParameter);
	EXPECT(simCr2Writes.empty());
}


void TestCheckDeviceAcknowledgedAndRetried() {
	ResetCase();
	simMasterAuto = true;
	simAckDevices = { 0x20 };
	I2cAdapterG4 adapter(&regs, 16000000);
	MasterAt(adapter);

	EXPECT(adapter.CheckDevice(0x20, 1) == ResultStatus::ok);

	ResetCase();
	simMasterAuto = true;
	I2cAdapterG4 silent(&regs, 16000000);
	MasterAt(silent);
	EXPECT(silent.CheckDevice(0x20, 3) == ResultStatus::error);
	EXPECT_EQ(CountStarts(), 3);
}


void TestScanFindsOnlyAckedAddresses() {
	ResetCase();
	simMasterAuto = true;
	simAckDevices = { 0x30, 0x50 };
	I2cAdapterG4 adapter(&regs, 16000000);
	MasterAt(adapter);

	uint8 list[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };
	Result<uint8> found = adapter.Scan(list, 8);
	EXPECT(found.IsOk());
	EXPECT_EQ(found.Value(), 2);
	EXPECT(list[0] == 0x30 && list[1] == 0x50);
}


void TestAsyncWriteCompletesAtStop() {
	ResetCase();
	I2cAdapterG4 adapter(&regs, 16000000);
	WireCallbacks(adapter);
	MasterAt(adapter);

	uint8 data[2] = { 0xAA, 0xBB };
	EXPECT(adapter.WriteByteArrayAsync(0x50, 0x10, 1, data, 2) == ResultStatus::ok);
	EXPECT(adapter.WriteByteArrayAsync(0x50, 0x10, 1, data, 2) == ResultStatus::busy);

	regs.ISR = I2C_ISR_TXIS;
	adapter.IrqHandler();
	regs.ISR = I2C_ISR_TXIS;
	adapter.IrqHandler();
	regs.ISR = I2C_ISR_TXIS;
	adapter.IrqHandler();
	EXPECT(SameWire({ 0x10, 0xAA, 0xBB }));

	regs.ISR = I2C_ISR_STOPF;
	adapter.IrqHandler();
	EXPECT_EQ(completeCount, 1);
	EXPECT(adapter.Await() == ResultStatus::ok);

	EXPECT_EQ(simCr2Writes.size(), 1);
	EXPECT((simCr2Writes[0] & I2C_CR2_SADD_Msk) == 0xA0);
	EXPECT_EQ(NBytesOf(simCr2Writes[0]), 3);
	EXPECT(simCr2Writes[0] & I2C_CR2_AUTOEND);
}


void TestAsyncReadRepeatsStartAfterRegister() {
	ResetCase();
	I2cAdapterG4 adapter(&regs, 16000000);
	WireCallbacks(adapter);
	MasterAt(adapter);
	simRxQueue = { 0x7A, 0x7B };

	uint8 out[2] = { 0, 0 };
	EXPECT(adapter.ReadByteArrayAsync(0x50, 0x20, 1, out, 2) == ResultStatus::ok);

	regs.ISR = I2C_ISR_TXIS;
	adapter.IrqHandler();
	EXPECT(SameWire({ 0x20 }));

	// The write phase is complete: the read starts with a repeated START.
	regs.ISR = I2C_ISR_TC;
	adapter.IrqHandler();
	EXPECT_EQ(simCr2Writes.size(), 2);
	EXPECT(simCr2Writes[1] & I2C_CR2_RD_WRN);
	EXPECT(simCr2Writes[1] & I2C_CR2_START);
	EXPECT_EQ(NBytesOf(simCr2Writes[1]), 2);

	regs.ISR = I2C_ISR_RXNE;
	adapter.IrqHandler();
	regs.ISR = I2C_ISR_RXNE;
	adapter.IrqHandler();
	EXPECT(out[0] == 0x7A && out[1] == 0x7B);

	regs.ISR = I2C_ISR_STOPF;
	adapter.IrqHandler();
	EXPECT_EQ(completeCount, 1);
}


void TestAsyncReadWithoutRegisterStartsAtOnce() {
	ResetCase();
	I2cAdapterG4 adapter(&regs, 16000000);
	WireCallbacks(adapter);
	MasterAt(adapter);
	simRxQueue = { 0x01 };

	uint8 out[1] = { 0 };
	EXPECT(adapter.ReadByteArrayAsync(0x50, 0, 0, out, 1) == ResultStatus::ok);
	EXPECT_EQ(simCr2Writes.size(), 1);
	EXPECT(simCr2Writes[0] & I2C_CR2_RD_WRN);
	EXPECT(simCr2Writes[0] & I2C_CR2_START);

	regs.ISR = I2C_ISR_RXNE;
	adapter.IrqHandler();
	EXPECT(out[0] == 0x01);
	regs.ISR = I2C_ISR_STOPF;
	adapter.IrqHandler();
	EXPECT_EQ(completeCount, 1);
}


void TestAsyncNackEndsWithStopAndReportsError() {
	ResetCase();
	I2cAdapterG4 adapter(&regs, 16000000);
	WireCallbacks(adapter);
	MasterAt(adapter);

	uint8 data[1] = { 1 };
	EXPECT(adapter.WriteByteArrayAsync(0x50, 0x10, 1, data, 1) == ResultStatus::ok);

	// The NACK alone does not end the transfer: the controller's own STOP does, and the error is reported at that STOP.
	regs.ISR = I2C_ISR_NACKF;
	adapter.IrqHandler();
	EXPECT(errors.empty());
	EXPECT_EQ(CountStops(), 0);

	regs.ISR = I2C_ISR_STOPF;
	adapter.IrqHandler();
	EXPECT(errors.size() == 1 && errors[0] == I2cAdapterG4::Error::AcknowledgeFailure);
	EXPECT_EQ(CountStops(), 0);
	EXPECT_EQ(completeCount, 0);
	EXPECT((regs.ISR & I2C_ISR_STOPF) == 0);
	EXPECT(adapter.Await() == ResultStatus::error);
}


// A NACK on the address or on a data byte, in each mode the adapter uses (automatic end, software end, RELOAD), must not leave a
// STOP behind for the next transfer. The failing call returns error, and the next good transfer completes on the wire.
void RunNackThenGoodTransfer(const char* name, int mode, bool dataNack) {
	ResetCase();
	simMasterAuto = true;
	I2cAdapterG4 adapter(&regs, 16000000);
	WireCallbacks(adapter);
	MasterAt(adapter);

	simAckDevices.clear();
	simAckDevices.push_back(dataNack ? 0x50U : 0x51U);
	std::vector<uint8> payload(mode == 2 ? 300U : 4U, 0x5AU);
	uint8 readBuffer[2] = { 0, 0 };
	ResultStatus failed = ResultStatus::ok;

	if (mode == 1) {
		// The register byte of the write segment is the first data byte of the transfer.
		if (dataNack) {
			simNackDataAt = 1;
		}
		failed = adapter.ReadByteArray(0x50, 0x10, 1, readBuffer, 2);
	} else {
		if (dataNack) {
			simNackDataAt = mode == 2 ? 10U : 3U;
		}
		failed = adapter.WriteByteArray(0x50, 0x10, 1, payload.data(), static_cast<uint32>(payload.size()));
	}

	EXPECT(failed == ResultStatus::error);
	if (failed != ResultStatus::error) {
		std::fprintf(stderr, "case %s: first transfer result %d\n", name, static_cast<int>(failed));
	}
	EXPECT_EQ(simNackStops, 1);
	EXPECT_EQ(CountStops(), 0);
	EXPECT((regs.ISR & (I2C_ISR_STOPF | I2C_ISR_NACKF)) == 0);
	EXPECT(errors.empty());

	// The good transfer: the device acknowledges, and the bytes go out with no stale STOP.
	simAckDevices.clear();
	simAckDevices.push_back(0x50);
	simWritten.clear();
	simCr2Writes.clear();
	uint8 good[2] = { 0xAA, 0xBB };
	ResultStatus recovered = adapter.WriteByteArray(0x50, 0x10, 1, good, 2);
	if (recovered != ResultStatus::ok) {
		std::fprintf(stderr, "case %s: good transfer after the NACK returned %d\n", name, static_cast<int>(recovered));
	}
	EXPECT(recovered == ResultStatus::ok);
	EXPECT(SameWire({ 0x10, 0xAA, 0xBB }));
	EXPECT_EQ(CountStops(), 0);
	EXPECT_EQ(simNackStops, 1);
}


void TestNackThenGoodTransferInEveryMode() {
	RunNackThenGoodTransfer("address NACK, automatic end", 0, false);
	RunNackThenGoodTransfer("address NACK, software end", 1, false);
	RunNackThenGoodTransfer("address NACK, RELOAD", 2, false);
	RunNackThenGoodTransfer("data NACK, automatic end", 0, true);
	RunNackThenGoodTransfer("data NACK, software end", 1, true);
	RunNackThenGoodTransfer("data NACK, RELOAD", 2, true);
}


// The asynchronous path: a NACK is followed by the controller's STOP, and the next transfer completes at its own STOP.
void TestAsyncNackThenGoodTransferCompletes() {
	ResetCase();
	I2cAdapterG4 adapter(&regs, 16000000);
	WireCallbacks(adapter);
	MasterAt(adapter);

	uint8 data[1] = { 1 };
	EXPECT(adapter.WriteByteArrayAsync(0x50, 0x10, 1, data, 1) == ResultStatus::ok);
	regs.ISR = I2C_ISR_NACKF;
	adapter.IrqHandler();
	regs.ISR = I2C_ISR_STOPF;
	adapter.IrqHandler();
	EXPECT(errors.size() == 1 && errors[0] == I2cAdapterG4::Error::AcknowledgeFailure);
	EXPECT(adapter.Await() == ResultStatus::error);

	int stopWritesBefore = CountStops();
	EXPECT(adapter.WriteByteArrayAsync(0x50, 0x10, 1, data, 1) == ResultStatus::ok);
	regs.ISR = I2C_ISR_TXIS;
	adapter.IrqHandler();
	regs.ISR = I2C_ISR_TXIS;
	adapter.IrqHandler();
	regs.ISR = I2C_ISR_STOPF;
	adapter.IrqHandler();
	EXPECT_EQ(completeCount, 1);
	EXPECT(adapter.Await() == ResultStatus::ok);
	EXPECT_EQ(CountStops(), stopWritesBefore);
}


void TestAsyncBusErrorStopsAndArbitrationDoesNot() {
	ResetCase();
	I2cAdapterG4 adapter(&regs, 16000000);
	WireCallbacks(adapter);
	MasterAt(adapter);

	uint8 data[1] = { 1 };
	EXPECT(adapter.WriteByteArrayAsync(0x50, 0x10, 1, data, 1) == ResultStatus::ok);
	regs.ISR = I2C_ISR_BERR;
	adapter.IrqHandler();
	EXPECT(errors.size() == 1 && errors[0] == I2cAdapterG4::Error::MisplacedStartStop);
	// As the reference driver, a bus error writes no STOP: it flushes the transmit data, clears the address and count fields and ends.
	EXPECT_EQ(CountStops(), 0);
	EXPECT((regs.CR2.value & (I2C_CR2_SADD | I2C_CR2_NBYTES | I2C_CR2_RELOAD | I2C_CR2_RD_WRN)) == 0);

	int stopsBefore = CountStops();
	EXPECT(adapter.WriteByteArrayAsync(0x50, 0x10, 1, data, 1) == ResultStatus::ok);
	regs.ISR = I2C_ISR_ARLO;
	adapter.IrqHandler();
	EXPECT(errors.size() == 2 && errors[1] == I2cAdapterG4::Error::ArbitrationLost);
	EXPECT_EQ(CountStops(), stopsBefore);
}



// The timing invariant of the shared spec (shim/I2cV2TimingSpec.h), with the G4 analog filter delay of 50 ns to 90 ns.
const std::int64_t AnalogMinNs = 50;
const std::int64_t AnalogMaxNs = 90;
const I2CV2BusSpec StandardSpec = I2CV2StandardSpec;
const I2CV2BusSpec FastSpec = I2CV2FastSpec;


const char* TimingFailure(uint32 timing, uint32 clockHz, uint32 speedHz, bool analog, uint32 digital, const I2CV2BusSpec &spec, bool withBitRate) {
	return I2CV2TimingFailure(timing, clockHz, speedHz, analog, digital, AnalogMinNs, AnalogMaxNs, spec, withBitRate);
}


// Sets the speed and the filters of the adapter, and returns the status of SetParameters.
ResultStatus SetTiming(I2cAdapterG4 &adapter, I2cAdapterG4::Speed speed, bool analog, uint8 digital) {
	I2cAdapterG4::Parameters params;
	params.speed = speed;
	params.mode = I2cAdapterG4::Mode::Master;
	params.analogFilter = analog;
	params.digitalFilter = digital;
	return adapter.SetParameters(params);
}


void TestTimingMeetsBusLimitsAcrossClocks() {
	const uint32 digitalValues[3] = { 0, 3, 15 };
	int supported = 0;

	for (uint32 mhz = 4; mhz <= 170; mhz++) {
		for (int fast = 0; fast < 2; fast++) {
			for (int analog = 0; analog < 2; analog++) {
				for (uint32 digital : digitalValues) {
					ResetCase();
					uint32 clockHz = mhz * 1000000U;
					I2cAdapterG4 adapter(&regs, clockHz);
					I2cAdapterG4::Speed speed = fast ? I2cAdapterG4::Speed::Fast : I2cAdapterG4::Speed::Standard;
					uint32 speedHz = fast ? 400000U : 100000U;
					const I2CV2BusSpec &spec = fast ? FastSpec : StandardSpec;

					ResultStatus status = SetTiming(adapter, speed, analog != 0, static_cast<uint8>(digital));
					if (status == ResultStatus::ok) {
						supported++;
						const char* failure = TimingFailure(simInitTiming, clockHz, speedHz, analog != 0, digital, spec, true);
						if (failure != nullptr) {
							failureCount++;
							std::fprintf(stderr, "TestI2CAdapterG4.cpp: %llu MHz, %s, analog %d, digital %llu: %s (TIMINGR 0x%08llX)\n",
								static_cast<unsigned long long>(mhz), fast ? "Fast" : "Standard", analog, static_cast<unsigned long long>(digital), failure, static_cast<unsigned long long>(simInitTiming));
						}
					} else {
						EXPECT(status == ResultStatus::notSupported);
						EXPECT(I2CV2SdadelHasNoValue(clockHz, analog != 0, digital, AnalogMinNs, AnalogMaxNs, spec));
					}
				}
			}
		}
	}

	EXPECT(supported > 0);
}


// The RM0444 examples of Table 173 for 16 MHz: Standard 100 kHz, TIMINGR 0x30420F13, and Fast 400 kHz, TIMINGR 0x10320309, both
// with the analog filter on and DNF 0. The examples meet the bus limits. The bit-rate condition is left out for them, because the
// examples put a longer SCL synchronisation in the period than the shortest one the invariant assumes.
void TestRmExampleMeetsBusLimits() {
	EXPECT(TimingFailure(0x30420F13, 16000000, 100000, true, 0, StandardSpec, false) == nullptr);
	EXPECT(TimingFailure(0x10320309, 16000000, 400000, true, 0, FastSpec, false) == nullptr);
}


// The loop form of the timing search, kept as the reference the closed form of G4/I2cTimingG4.h must match. It tries each
// prescaler and rounds each step on its own.
bool ReferenceCompute(std::uint32_t clockHz, std::uint32_t speedHz, bool analogFilter, std::uint32_t analogMinNs, std::uint32_t analogMaxNs, std::uint8_t digitalFilter, std::uint32_t &timing) {
	const std::int64_t NsPerSecond = 1000000000;
	const I2CV2BusSpec &limits = speedHz == 100000 ? I2CV2StandardSpec : I2CV2FastSpec;
	const std::int64_t f = clockHz;
	const std::int64_t speed = speedHz;
	const std::int64_t d = digitalFilter;
	const std::int64_t tafMin = analogFilter ? analogMinNs : 0;
	const std::int64_t tafMax = analogFilter ? analogMaxNs : 0;
	auto ceilDiv = [](std::int64_t numerator, std::int64_t denominator) -> std::int64_t {
		return numerator <= 0 ? 0 : (numerator + denominator - 1) / denominator;
	};
	const std::int64_t sync = (tafMin * f) / NsPerSecond + d + 2;

	for(std::int64_t presc = 0; presc <= 15; presc++) {
		const std::int64_t tp = presc + 1;
		std::int64_t low = ceilDiv(limits.lowNs * f - sync * NsPerSecond, tp * NsPerSecond);
		std::int64_t high = ceilDiv(limits.highNs * f - sync * NsPerSecond, tp * NsPerSecond);
		low = low < 1 ? 1 : low;
		high = high < 1 ? 1 : high;

		const std::int64_t period = (low + high) * tp + 2 * sync;
		if(period * speed < f) {
			low += ceilDiv(f - period * speed, speed * tp);
		}

		if(low - 1 > 255 || high - 1 > 255) {
			continue;
		}

		const std::int64_t hold = (limits.fallNs - tafMin) * f - (d + 3) * NsPerSecond;
		const std::int64_t sdadel = ceilDiv(hold, tp * NsPerSecond);
		const std::int64_t valid = (limits.dataValidMaxNs - limits.riseNs - tafMax) * f - (d + 4) * NsPerSecond;
		if(valid < 0 || sdadel * tp * NsPerSecond > valid || sdadel > 15) {
			continue;
		}

		const std::int64_t setup = ceilDiv((limits.riseNs + limits.setupNs) * f, tp * NsPerSecond);
		const std::int64_t scldel = setup > 0 ? setup - 1 : 0;
		if(scldel > 15) {
			continue;
		}

		timing = static_cast<std::uint32_t>((presc << 28) | (scldel << 20) | (sdadel << 16) | ((high - 1) << 8) | (low - 1));
		return true;
	}

	return false;
}


// The closed form gives the same answer as the loop form at every clock from 4 to 170 MHz, for both speeds, the analog filter on and
// off, every DNF from 0 to 15, and both families' analog filter delays (G4 50 to 90 ns, G0 50 to 260 ns).
void TestClosedFormEqualsLoopForm() {
	const std::uint32_t analogMaxValues[2] = { 90, 260 };
	int compared = 0;

	for(std::uint32_t mhz = 4; mhz <= 170; mhz++) {
		for(int fast = 0; fast < 2; fast++) {
			for(int analog = 0; analog < 2; analog++) {
				for(std::uint32_t maxIndex = 0; maxIndex < 2; maxIndex++) {
					for(std::uint32_t digital = 0; digital <= 15; digital++) {
						std::uint32_t speedHz = fast ? 400000U : 100000U;
						std::uint32_t expected = 0;
						std::uint32_t actual = 0;
						bool wanted = ReferenceCompute(mhz * 1000000U, speedHz, analog != 0, 50, analogMaxValues[maxIndex], static_cast<std::uint8_t>(digital), expected);
						bool got = I2cTimingG4::Compute(mhz * 1000000U, speedHz, analog != 0, 50, analogMaxValues[maxIndex], static_cast<std::uint8_t>(digital), actual);
						compared++;
						if(wanted != got || (wanted && expected != actual)) {
							failureCount++;
							std::fprintf(stderr, "TestI2CAdapterG4.cpp: %llu MHz, %s, analog %d, tAF max %llu, digital %llu: loop 0x%08llX (%d), closed 0x%08llX (%d)\n",
								static_cast<unsigned long long>(mhz), fast ? "Fast" : "Standard", analog, static_cast<unsigned long long>(analogMaxValues[maxIndex]), static_cast<unsigned long long>(digital), static_cast<unsigned long long>(expected), wanted, static_cast<unsigned long long>(actual), got);
						}
					}
				}
			}
		}
	}

	EXPECT(compared == 167 * 2 * 2 * 2 * 16);
}


void TestSixteenMegahertzStandardAndFastAreSupported() {
	ResetCase();
	I2cAdapterG4 adapter(&regs, 16000000);
	EXPECT(SetTiming(adapter, I2cAdapterG4::Speed::Standard, true, 0) == ResultStatus::ok);
	EXPECT(SetTiming(adapter, I2cAdapterG4::Speed::Fast, true, 0) == ResultStatus::ok);
	EXPECT(SetTiming(adapter, I2cAdapterG4::Speed::Fast, true, 3) == ResultStatus::ok);
	EXPECT(SetTiming(adapter, I2cAdapterG4::Speed::Fast, true, 15) == ResultStatus::notSupported);
	EXPECT(I2CV2SdadelHasNoValue(16000000, true, 15, AnalogMinNs, AnalogMaxNs, FastSpec));
	EXPECT(SetTiming(adapter, I2cAdapterG4::Speed::FastPlus, true, 0) == ResultStatus::notSupported);
	EXPECT(SetTiming(adapter, I2cAdapterG4::Speed::Fast, true, 16) == ResultStatus::invalidParameter);
}


// The state of the adapter, which only a derived class can read.
class I2cStateProbe: public I2cAdapterG4 {
public:
	I2cStateProbe(I2C_TypeDef *i2c, uint32 busClockHz): I2cAdapterG4(i2c, busClockHz) { }

	PeripheryState State() const {
		return peripheryState;
	}
};


// Deinitialization() resets the one instance it was given, with LL_I2C_DeInit(), and nothing else: the call record names that
// instance, and the registers of the instance go back to their reset values.
void TestDeinitializationResetsOwnInstanceOnly() {
	ResetCase();
	I2cStateProbe adapter(&regs, 16000000);
	MasterAt(adapter);
	regs.CR1 |= I2C_CR1_TCIE;
	simI2cDeInitCalls.clear();

	EXPECT(adapter.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(simI2cDeInitCalls.size(), 1);
	EXPECT(simI2cDeInitCalls.size() == 1 && simI2cDeInitCalls[0].instance == &regs);
	EXPECT_EQ(regs.CR1, 0);
	EXPECT_EQ(regs.TIMINGR, 0);
	EXPECT(adapter.State() == IAdapter::PeripheryState::deinitialized);
}


// The interrupt enables of the adapter are off before the instance is reset: a slave listen enables ADDR, NACK, ERR and STOP.
void TestDeinitializationEndsInterruptsBeforeReset() {
	ResetCase();
	I2cStateProbe adapter(&regs, 16000000);
	ListenAt(adapter, 0x42);
	EXPECT(regs.CR1 & I2C_CR1_ADDRIE);
	simI2cDeInitCalls.clear();

	EXPECT(adapter.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(simI2cDeInitCalls.size(), 1);
	EXPECT(simI2cDeInitCalls.size() == 1 && (simI2cDeInitCalls[0].cr1Before & (I2C_CR1_ADDRIE | I2C_CR1_NACKIE | I2C_CR1_ERRIE | I2C_CR1_STOPIE)) == 0);
}


// Every operation that returns a status refuses with noInit after Deinitialization().
void TestOperationsRefuseAfterDeinitialization() {
	ResetCase();
	I2cStateProbe adapter(&regs, 16000000);
	MasterAt(adapter);
	EXPECT(adapter.Deinitialization() == ResultStatus::ok);

	uint8 buffer[4] = {};
	uint8 data = 0;
	EXPECT(adapter.CheckDevice(0x20, 1) == ResultStatus::noInit);
	EXPECT(adapter.CheckDeviceAsync(0x20, 1) == ResultStatus::noInit);
	EXPECT(adapter.Scan(buffer, 4).Error() == ResultStatus::noInit);
	EXPECT(adapter.ScanAsync(buffer, 4).Error() == ResultStatus::noInit);
	EXPECT(adapter.WriteByteArray(0x20, 0, 1, &data, 1) == ResultStatus::noInit);
	EXPECT(adapter.ReadByteArray(0x20, 0, 1, &data, 1) == ResultStatus::noInit);
	EXPECT(adapter.WriteByteArrayAsync(0x20, 0, 1, &data, 1) == ResultStatus::noInit);
	EXPECT(adapter.ReadByteArrayAsync(0x20, 0, 1, &data, 1) == ResultStatus::noInit);
	EXPECT(adapter.Write(0x20, static_cast<uint8>(0), static_cast<uint8>(1)) == ResultStatus::noInit);
	EXPECT(adapter.Await() == ResultStatus::noInit);
	EXPECT(adapter.SetSlaveListen(true) == ResultStatus::noInit);
	EXPECT(adapter.State() == IAdapter::PeripheryState::deinitialized);
}


// A refused SetParameters() leaves the adapter refused. A valid one brings it back, and a device answers again.
void TestSetParametersAfterDeinitializationWorksAgain() {
	ResetCase();
	I2cStateProbe adapter(&regs, 16000000);
	MasterAt(adapter);
	EXPECT(adapter.Deinitialization() == ResultStatus::ok);

	I2cAdapterG4::Parameters bad;
	bad.speed = I2cAdapterG4::Speed::Standard;
	bad.mode = I2cAdapterG4::Mode::Master;
	bad.digitalFilter = 16;
	EXPECT(adapter.SetParameters(bad) == ResultStatus::invalidParameter);
	EXPECT(adapter.State() == IAdapter::PeripheryState::deinitialized);
	EXPECT(adapter.CheckDevice(0x20, 1) == ResultStatus::noInit);

	I2cAdapterG4::Parameters good;
	good.speed = I2cAdapterG4::Speed::Standard;
	good.mode = I2cAdapterG4::Mode::Master;
	EXPECT(adapter.SetParameters(good) == ResultStatus::ok);
	EXPECT(adapter.State() == IAdapter::PeripheryState::initialized);

	simMasterAuto = true;
	simAckDevices = { 0x20 };
	EXPECT(adapter.CheckDevice(0x20, 1) == ResultStatus::ok);
}


// A failing before-hook stops the call with its status, and the adapter is unchanged. The after-hook runs last, with the state
// already deinitialized and the instance already reset.
void TestHookOrderAndFailingBeforeHook() {
	ResetCase();
	I2cStateProbe adapter(&regs, 16000000);
	MasterAt(adapter);
	int afterCount = 0;
	adapter.beforePeripheryDeinitialization = [] () -> ResultStatus { return ResultStatus::busy; };
	adapter.afterPeripheryDeinitialization = [&afterCount] () -> ResultStatus {
		afterCount++;
		return ResultStatus::ok;
	};
	EXPECT(adapter.Deinitialization() == ResultStatus::busy);
	EXPECT(simI2cDeInitCalls.empty());
	EXPECT_EQ(afterCount, 0);
	EXPECT(adapter.State() == IAdapter::PeripheryState::initialized);

	ResetCase();
	I2cStateProbe ordered(&regs, 16000000);
	MasterAt(ordered);
	// The after hook writes two values into one struct, which its lambda captures with the adapter: two pointers, which a Callback::Function holds.
	struct AfterHookValues {
		size_t resets = 0;
		IAdapter::PeripheryState state = IAdapter::PeripheryState::notInitialized;
	};
	AfterHookValues values;
	size_t& resetsSeenByAfterHook = values.resets;
	IAdapter::PeripheryState& stateSeenByAfterHook = values.state;
	ordered.afterPeripheryDeinitialization = [&values, &ordered] () -> ResultStatus {
		values.resets = simI2cDeInitCalls.size();
		values.state = ordered.State();
		return ResultStatus::ok;
	};
	simI2cDeInitCalls.clear();
	EXPECT(ordered.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(resetsSeenByAfterHook, 1);
	EXPECT(stateSeenByAfterHook == IAdapter::PeripheryState::deinitialized);
}


// When LL_I2C_DeInit() returns ERROR, the call returns error, the state stays initialized and the after-hook does not run.
void TestLlErrorKeepsStateAndSkipsAfterHook() {
	ResetCase();
	I2cStateProbe adapter(&regs, 16000000);
	MasterAt(adapter);
	int afterCount = 0;
	adapter.afterPeripheryDeinitialization = [&afterCount] () -> ResultStatus {
		afterCount++;
		return ResultStatus::ok;
	};
	simI2cDeInitResult = ERROR;
	simI2cDeInitCalls.clear();

	EXPECT(adapter.Deinitialization() == ResultStatus::error);
	EXPECT_EQ(simI2cDeInitCalls.size(), 1);
	EXPECT_EQ(afterCount, 0);
	EXPECT(adapter.State() == IAdapter::PeripheryState::initialized);
	simI2cDeInitResult = SUCCESS;
}


// The destructor of an initialized adapter resets its instance, and the destructor of a never-initialized one calls nothing.
void TestDestructorResetsOnlyInitializedAdapter() {
	ResetCase();
	simI2cDeInitCalls.clear();
	{
		I2cAdapterG4 adapter(&regs, 16000000);
		MasterAt(adapter);
	}
	EXPECT_EQ(simI2cDeInitCalls.size(), 1);

	{
		I2cAdapterG4 never(&regs, 16000000);
	}
	EXPECT_EQ(simI2cDeInitCalls.size(), 1);
}


}


int main() {
	TestOwnAddressIsInBitsSevenToOne();
	TestWriteTransactionCallbacks();
	TestReadTransactionCallbacks();
	TestAddressForAnotherDeviceIsRefused();
	TestBusErrorAbortsTransferAndServesNext();
	TestArbitrationLossAndOverrunAbort();
	TestSetSlaveListenArmsListen();
	TestHoldKeepsBusStretched();
	TestReleaseServesTheMatchAgain();
	TestHoldOutsideCallbackIsBusy();
	TestRepeatedStartOrder();
	TestProbeGivesMatchAndStop();
	TestStopListenDuringHoldReleasesBus();
	TestHoldEnablesOnlyErrorNackAndStop();
	TestErrorDuringHoldEndsIt();
	TestErrorDuringHoldDoesNotReplayMatch();
	TestStopListenWithoutHoldResetsPe();
	TestBusErrorDuringWriteThenStopGivesErrorOnly();
	TestStopFromThreadMidWriteResetsPe();
	TestHoldWithoutStretchingIsNotSupported();
	TestHoldOutsideCallbackWithoutStretchingIsNotSupported();
	TestReleaseWithoutHoldDoesNothing();
	TestInitEnablesPeAsLlInitDoes();
	TestStopListenReadsPeBackBeforeSetting();
	TestStopListenWithStuckPeIsBounded();
	TestStopWhenNotListeningTouchesNothing();
	TestMasterCallsRefusedInSlaveMode();
	TestSetParametersBusyWhileListening();
	TestSetParametersBusyWhileHoldIsPending();
	TestSetParametersBusyWhileReplayIsPending();
	TestStopInsideMatchLeavesNothingArmed();
	TestStopInsideHeldMatchLeavesNothingArmed();
	TestBlockingWriteWithOneByteRegister();
	TestBlockingReadWithTwoByteRegisterRepeatsStart();
	TestWriteLongerThan255UsesReload();
	TestReadLongerThan255UsesReload();
	TestBlockingNackEndsWithStopAndReturnsError();
	TestBlockingTimeoutWithoutDevice();
	TestArgumentRulesAreRefusedBeforeTheBus();
	TestCheckDeviceAcknowledgedAndRetried();
	TestScanFindsOnlyAckedAddresses();
	TestAsyncWriteCompletesAtStop();
	TestAsyncReadRepeatsStartAfterRegister();
	TestAsyncReadWithoutRegisterStartsAtOnce();
	TestAsyncNackEndsWithStopAndReportsError();
	TestAsyncBusErrorStopsAndArbitrationDoesNot();
	TestTimingMeetsBusLimitsAcrossClocks();
	TestRmExampleMeetsBusLimits();
	TestSixteenMegahertzStandardAndFastAreSupported();
	TestClosedFormEqualsLoopForm();
	TestNackThenGoodTransferInEveryMode();
	TestAsyncNackThenGoodTransferCompletes();

	TestDeinitializationResetsOwnInstanceOnly();
	TestDeinitializationEndsInterruptsBeforeReset();
	TestOperationsRefuseAfterDeinitialization();
	TestSetParametersAfterDeinitializationWorksAgain();
	TestHookOrderAndFailingBeforeHook();
	TestLlErrorKeepsStateAndSkipsAfterHook();
	TestDestructorResetsOnlyInitializedAdapter();

	if (failureCount != 0) {
		std::fprintf(stderr, "%d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("all G4 I2C checks passed\n");
	return 0;
}
