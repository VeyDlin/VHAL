#include <VHAL.h>
#include <Stm32G0I2cSim.h>
#include <I2cV2TimingSpec.h>
#include <Adapter/Port/STM32/G0/I2cAdapterG0.h>
#include <cstdint>
#include <cstdio>
#include <vector>


// Host tests of the G0 I2C slave, on the I2C v2 register model of this folder (shim/Stm32G0I2cSim.h), the same model as the G4. The cases are the G4 slave cases:
// the own address on the wire, the write and read callbacks, STOP, the refusal of another address, and the abort on a bus error,
// arbitration loss and overrun. The G0 also checks the timing and the analog filter the parameters ask for, and refuses a kernel
// clock the timing values are not for. The test sets ISR before each interrupt, so every step of a transaction is fixed.


namespace {


int failureCount = 0;

I2C_TypeDef regs;
std::vector<I2cAdapterG0::Error> errors;
std::vector<bool> addressMatches;
std::vector<uint8> received;
std::vector<bool> stops;
int endTransferCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestI2CAdapterG0.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestI2CAdapterG0.cpp:%d: check failed: %s (actual %llu, expected %llu)\n", line, expression, actual, expected);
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
}


// The ISR value of an address match for a 7-bit address: the address in ADDCODE (bits 17 to 23), and DIR set for a read.
uint32 AddressMatchIsr(uint8 address, bool isRead) {
	return I2C_ISR_ADDR | (static_cast<uint32>(address) << I2C_ISR_ADDCODE_Pos) | (isRead ? I2C_ISR_DIR : 0U);
}


void WireCallbacks(I2cAdapterG0 &adapter) {
	adapter.onError = [](I2cAdapterG0::Error error) {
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


void ListenAt(I2cAdapterG0 &adapter, uint8 address) {
	I2cAdapterG0::Parameters params;
	params.speed = I2cAdapterG0::Speed::Standard;
	params.mode = I2cAdapterG0::Mode::Slave;
	params.slaveAddress = address;
	EXPECT(adapter.SetParameters(params) == ResultStatus::ok);
	EXPECT(adapter.SetSlaveListen(true) == ResultStatus::ok);
}


void TestOwnAddressIsInBitsSevenToOne() {
	ResetCase();
	I2cAdapterG0 adapter(&regs, 16000000);
	ListenAt(adapter, 0x50);

	// The 7-bit address goes to OA1 (bits 7:1), and OA1EN enables it. An unshifted address answers the wrong address.
	EXPECT_EQ(simInitOwnAddress1, 0xA0);
	EXPECT_EQ(regs.OAR1 & I2C_OAR1_OA1, 0xA0);
	EXPECT(regs.OAR1 & I2C_OAR1_OA1EN);
}


void TestWriteTransactionCallbacks() {
	ResetCase();
	I2cAdapterG0 adapter(&regs, 16000000);
	WireCallbacks(adapter);
	ListenAt(adapter, 0x50);

	regs.ISR = AddressMatchIsr(0x50, false);
	adapter.IrqHandler();
	EXPECT_EQ(addressMatches.size(), 1);
	EXPECT(addressMatches.size() == 1 && addressMatches[0] == false);
	EXPECT((regs.ISR & I2C_ISR_ADDR) == 0);
	EXPECT(regs.CR1 & I2C_CR1_RXIE);
	EXPECT((regs.CR1 & I2C_CR1_TXIE) == 0);

	simRxQueue = { 0x12 };
	regs.ISR = I2C_ISR_RXNE;
	adapter.IrqHandler();
	EXPECT_EQ(received.size(), 1);
	EXPECT(received.size() == 1 && received[0] == 0x12);

	regs.ISR = I2C_ISR_STOPF;
	adapter.IrqHandler();
	EXPECT_EQ(stops.size(), 1);
	EXPECT(stops.size() == 1 && stops[0] == false);
	EXPECT_EQ(endTransferCount, 1);
	EXPECT((regs.ISR & I2C_ISR_STOPF) == 0);
}


void TestReadTransactionCallbacks() {
	ResetCase();
	I2cAdapterG0 adapter(&regs, 16000000);
	WireCallbacks(adapter);
	ListenAt(adapter, 0x50);

	regs.ISR = AddressMatchIsr(0x50, true);
	adapter.IrqHandler();
	EXPECT(addressMatches.size() == 1 && addressMatches[0] == true);
	EXPECT(regs.CR1 & I2C_CR1_TXIE);
	EXPECT((regs.CR1 & I2C_CR1_RXIE) == 0);

	regs.ISR = I2C_ISR_TXIS;
	adapter.IrqHandler();
	EXPECT_EQ(simWritten.size(), 1);
	EXPECT(simWritten.size() == 1 && simWritten[0] == 0x77);

	regs.ISR = I2C_ISR_STOPF;
	adapter.IrqHandler();
	EXPECT(stops.size() == 1 && stops[0] == true);
	EXPECT_EQ(endTransferCount, 1);
}


void TestAddressForAnotherDeviceIsRefused() {
	ResetCase();
	I2cAdapterG0 adapter(&regs, 16000000);
	WireCallbacks(adapter);
	ListenAt(adapter, 0x50);

	regs.ISR = AddressMatchIsr(0x51, false);
	adapter.IrqHandler();
	EXPECT(errors.size() == 1 && errors[0] == I2cAdapterG0::Error::SlaveAddressMatch);
	EXPECT(addressMatches.empty());
	EXPECT((regs.ISR & I2C_ISR_ADDR) == 0);
}


void TestBusErrorAbortsTransferAndServesNext() {
	ResetCase();
	I2cAdapterG0 adapter(&regs, 16000000);
	WireCallbacks(adapter);
	ListenAt(adapter, 0x50);

	regs.ISR = AddressMatchIsr(0x50, false);
	adapter.IrqHandler();

	regs.ISR = I2C_ISR_BERR;
	adapter.IrqHandler();
	EXPECT(errors.size() == 1 && errors[0] == I2cAdapterG0::Error::MisplacedStartStop);
	EXPECT((regs.ISR & I2C_ISR_BERR) == 0);
	EXPECT((regs.CR1 & (I2C_CR1_TXIE | I2C_CR1_RXIE)) == 0);

	regs.ISR = AddressMatchIsr(0x50, true);
	adapter.IrqHandler();
	EXPECT(addressMatches.size() == 2 && addressMatches[1] == true);
}


void TestArbitrationLossAndOverrunAbort() {
	ResetCase();
	I2cAdapterG0 adapter(&regs, 16000000);
	WireCallbacks(adapter);
	ListenAt(adapter, 0x50);

	regs.ISR = I2C_ISR_ARLO;
	adapter.IrqHandler();
	EXPECT(errors.size() == 1 && errors[0] == I2cAdapterG0::Error::ArbitrationLost);
	EXPECT((regs.ISR & I2C_ISR_ARLO) == 0);

	regs.ISR = I2C_ISR_OVR;
	adapter.IrqHandler();
	EXPECT(errors.size() == 2 && errors[1] == I2cAdapterG0::Error::OverUnderRun);
	EXPECT((regs.ISR & I2C_ISR_OVR) == 0);
}


// The result of HoldSlave as the first address match callback saw it.
ResultStatus firstMatchHoldResult = ResultStatus::notSupported;


// Holds the bus at the first address match only, so a second match in the same case is served without a hold.
void HoldFirstMatch(I2cAdapterG0 &adapter) {
	adapter.onSlaveAddressMatch = [&adapter](bool isRead) {
		addressMatches.push_back(isRead);
		if (addressMatches.size() == 1) {
			firstMatchHoldResult = adapter.HoldSlave();
		}
	};
}


void TestSetSlaveListenArmsListen() {
	ResetCase();
	I2cAdapterG0 adapter(&regs, 16000000);
	I2cAdapterG0::Parameters params;
	params.speed = I2cAdapterG0::Speed::Standard;
	params.mode = I2cAdapterG0::Mode::Slave;
	params.slaveAddress = 0x50;
	EXPECT(adapter.SetParameters(params) == ResultStatus::ok);

	EXPECT(adapter.SetSlaveListen(true) == ResultStatus::ok);
	EXPECT(regs.CR1 & I2C_CR1_ADDRIE);
}


void TestHoldKeepsBusStretched() {
	ResetCase();
	I2cAdapterG0 adapter(&regs, 16000000);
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
	I2cAdapterG0 adapter(&regs, 16000000);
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
	I2cAdapterG0 adapter(&regs, 16000000);
	ListenAt(adapter, 0x50);

	EXPECT(adapter.HoldSlave() == ResultStatus::busy);
}


void TestRepeatedStartOrder() {
	ResetCase();
	I2cAdapterG0 adapter(&regs, 16000000);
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
	I2cAdapterG0 adapter(&regs, 16000000);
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
	I2cAdapterG0 adapter(&regs, 16000000);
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
	I2cAdapterG0 adapter(&regs, 16000000);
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
	I2cAdapterG0 adapter(&regs, 16000000);
	WireCallbacks(adapter);
	HoldFirstMatch(adapter);
	ListenAt(adapter, 0x50);

	regs.ISR = AddressMatchIsr(0x50, false);
	adapter.IrqHandler();
	EXPECT(firstMatchHoldResult == ResultStatus::ok);

	regs.ISR = I2C_ISR_BERR;
	adapter.IrqHandler();
	EXPECT(errors.size() == 1 && errors[0] == I2cAdapterG0::Error::MisplacedStartStop);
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
	I2cAdapterG0 adapter(&regs, 16000000);
	WireCallbacks(adapter);
	HoldFirstMatch(adapter);
	ListenAt(adapter, 0x50);

	regs.ISR = AddressMatchIsr(0x50, false);
	adapter.IrqHandler();
	EXPECT(firstMatchHoldResult == ResultStatus::ok);

	regs.ISR = AddressMatchIsr(0x50, false) | I2C_ISR_BERR;
	adapter.IrqHandler();
	EXPECT(errors.size() == 1 && errors[0] == I2cAdapterG0::Error::MisplacedStartStop);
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
	I2cAdapterG0 adapter(&regs, 16000000);
	ListenAt(adapter, 0x50);

	uint32 disablesBefore = simPeDisableCount;
	EXPECT(adapter.SetSlaveListen(false) == ResultStatus::ok);
	EXPECT_EQ(simPeDisableCount - disablesBefore, 1);
	EXPECT(regs.CR1 & I2C_CR1_PE);
}


// With clock stretching off a hold is refused: SupportsSlaveHold is false, HoldSlave returns notSupported, and the match is
// finished as usual.
void TestHoldWithoutStretchingIsNotSupported() {
	ResetCase();
	I2cAdapterG0 adapter(&regs, 16000000);
	adapter.onSlaveAddressMatch = [&adapter](bool isRead) {
		addressMatches.push_back(isRead);
		firstMatchHoldResult = adapter.HoldSlave();
	};

	I2cAdapterG0::Parameters params;
	params.speed = I2cAdapterG0::Speed::Standard;
	params.mode = I2cAdapterG0::Mode::Slave;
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
	I2cAdapterG0 adapter(&regs, 16000000);
	I2cAdapterG0::Parameters params;
	params.speed = I2cAdapterG0::Speed::Standard;
	params.mode = I2cAdapterG0::Mode::Slave;
	params.slaveAddress = 0x50;
	params.clockStretching = false;
	EXPECT(adapter.SetParameters(params) == ResultStatus::ok);
	EXPECT(adapter.SetSlaveListen(true) == ResultStatus::ok);

	EXPECT(adapter.HoldSlave() == ResultStatus::notSupported);
}


// ReleaseSlave with no hold returns ok and leaves the match interrupt as it was.
void TestReleaseWithoutHoldDoesNothing() {
	ResetCase();
	I2cAdapterG0 adapter(&regs, 16000000);
	ListenAt(adapter, 0x50);

	EXPECT(regs.CR1 & I2C_CR1_ADDRIE);
	EXPECT(adapter.ReleaseSlave() == ResultStatus::ok);
	EXPECT(regs.CR1 & I2C_CR1_ADDRIE);
}


// LL_I2C_Init ends by enabling the peripheral (stm32g0xx_ll_i2c.c, LL_I2C_Init, "Enable the selected I2Cx Peripheral"), so a
// configured adapter has PE set.
void TestInitEnablesPeAsLlInitDoes() {
	ResetCase();
	I2cAdapterG0 adapter(&regs, 16000000);
	ListenAt(adapter, 0x50);

	EXPECT(regs.CR1 & I2C_CR1_PE);
}


// The PE reset reads PE back after the clear and sets it only once the read shows 0. On the chip one read is enough.
void TestStopListenReadsPeBackBeforeSetting() {
	ResetCase();
	I2cAdapterG0 adapter(&regs, 16000000);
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
	I2cAdapterG0 adapter(&regs, 16000000);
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


I2cAdapterG0::Parameters MasterParameters() {
	I2cAdapterG0::Parameters params;
	params.speed = I2cAdapterG0::Speed::Standard;
	params.mode = I2cAdapterG0::Mode::Master;
	return params;
}


// A stop of a port that is not listening touches nothing and returns ok.
void TestStopWhenNotListeningTouchesNothing() {
	ResetCase();
	I2cAdapterG0 adapter(&regs, 16000000);
	I2cAdapterG0::Parameters params = MasterParameters();
	params.mode = I2cAdapterG0::Mode::Slave;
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
	I2cAdapterG0 adapter(&regs, 16000000);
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
	I2cAdapterG0 adapter(&regs, 16000000);
	ListenAt(adapter, 0x50);

	EXPECT(adapter.SetParameters(MasterParameters()) == ResultStatus::busy);
	EXPECT(adapter.SetSlaveListen(false) == ResultStatus::ok);
	EXPECT(adapter.SetParameters(MasterParameters()) == ResultStatus::ok);
}


// SetParameters is refused with busy while a hold is pending, and the held match stays held.
void TestSetParametersBusyWhileHoldIsPending() {
	ResetCase();
	I2cAdapterG0 adapter(&regs, 16000000);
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
	I2cAdapterG0 adapter(&regs, 16000000);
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


// A BERR in the middle of a write ends the transfer with onError. The STOPF that follows it reports nothing (ruling 35).
void TestBusErrorDuringWriteThenStopGivesErrorOnly() {
	ResetCase();
	I2cAdapterG0 adapter(&regs, 16000000);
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

	EXPECT(errors.size() == 1 && errors[0] == I2cAdapterG0::Error::MisplacedStartStop);
	EXPECT(stops.empty());
	EXPECT_EQ(endTransferCount, 0);
	EXPECT_EQ(addressMatches.size(), 1);
}


// A stop from a thread in the middle of a write resets PE: the unread byte and the pending flags are cleared, so SCL is not held.
// The cut transfer gets no Stop and no EndTransfer, and no later interrupt calls a callback.
void TestStopFromThreadMidWriteResetsPe() {
	ResetCase();
	I2cAdapterG0 adapter(&regs, 16000000);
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


// A stop inside the address-match callback resets PE, and leaves nothing armed: the match step enables nothing after the callback,
// and no later interrupt calls a callback.
void TestStopInsideMatchLeavesNothingArmed() {
	ResetCase();
	I2cAdapterG0 adapter(&regs, 16000000);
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
	I2cAdapterG0 adapter(&regs, 16000000);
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


void MasterAt(I2cAdapterG0 &adapter) {
	I2cAdapterG0::Parameters params;
	params.speed = I2cAdapterG0::Speed::Standard;
	params.mode = I2cAdapterG0::Mode::Master;
	EXPECT(adapter.SetParameters(params) == ResultStatus::ok);

	// The initialisation writes CR2 once (the auto-end mode). The transfer checks see only the writes of the transfer.
	simCr2Writes.clear();
}


uint32 NBytesOf(uint32 cr2) {
	return (cr2 & I2C_CR2_NBYTES_Msk) >> I2C_CR2_NBYTES_Pos;
}


void TestBlockingReadWithTwoByteRegisterRepeatsStart() {
	ResetCase();
	simMasterAuto = true;
	simAckDevices = { 0x50 };
	simRxQueue = { 0x11, 0x22 };
	I2cAdapterG0 adapter(&regs, 16000000);
	MasterAt(adapter);

	uint8 out[2] = { 0, 0 };
	EXPECT(adapter.ReadByteArray(0x50, 0x1234, 2, out, 2) == ResultStatus::ok);
	EXPECT(out[0] == 0x11 && out[1] == 0x22);
	EXPECT(simWritten.size() == 2 && simWritten[0] == 0x12 && simWritten[1] == 0x34);
	EXPECT_EQ(simCr2Writes.size(), 2);
	EXPECT(simCr2Writes.size() == 2 && (simCr2Writes[1] & I2C_CR2_RD_WRN) != 0);
}


// A probe reads the state that the port keeps, which the public API does not show.
class I2cProbeG0 : public I2cAdapterG0 {
public:
	I2cProbeG0(I2C_TypeDef *i2c, uint32 busClockHz): I2cAdapterG0(i2c, busClockHz) { }

	PeripheryState State() const {
		return peripheryState;
	}

	ResultStatus TransferState() const {
		return state;
	}
};


// The interrupt enables of the master and of the slave listen, as the reset finds them.
const uint32 TransferInterruptMask = I2C_CR1_TXIE | I2C_CR1_RXIE | I2C_CR1_ADDRIE | I2C_CR1_NACKIE | I2C_CR1_STOPIE | I2C_CR1_TCIE | I2C_CR1_ERRIE;


// Deinitialization() ends the transfer in flight and the slave listen before the reset of its own instance, and the reset finds
// every interrupt enable off. The instance is left at its reset values, and the transfer state is ready.
void TestDeinitializationEndsTransfersBeforeItsReset() {
	ResetCase();
	simDeInitCalls.clear();
	simMasterAuto = false;
	simAckDevices = { 0x50 };
	I2cProbeG0 i2c(&regs, 16000000);
	MasterAt(i2c);

	EXPECT(i2c.SetSlaveListen(true) == ResultStatus::ok);
	static uint8 data[2] = { 1, 2 };
	EXPECT(i2c.WriteByteArrayAsync(0x50, 0x05, 1, data, 2) == ResultStatus::ok);
	EXPECT(i2c.TransferState() == ResultStatus::busy);
	EXPECT((regs.CR1 & TransferInterruptMask) != 0);

	EXPECT(i2c.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(simDeInitCalls.size(), 1);
	EXPECT(simDeInitCalls.size() == 1 && simDeInitCalls[0] == &regs);
	EXPECT_EQ(simDeInitCr1AtReset & TransferInterruptMask, 0);
	EXPECT_EQ(regs.CR1, 0);
	EXPECT(i2c.TransferState() == ResultStatus::ready);
	EXPECT(i2c.State() == IAdapter::PeripheryState::deinitialized);
}


// A failing before-hook stops the call: the instance is not reset and the state stays initialized.
void TestFailingBeforeHookLeavesInstanceAlone() {
	ResetCase();
	simDeInitCalls.clear();
	I2cProbeG0 i2c(&regs, 16000000);
	MasterAt(i2c);
	i2c.beforePeripheryDeinitialization = []() -> ResultStatus {
		return ResultStatus::busy;
	};

	EXPECT(i2c.Deinitialization() == ResultStatus::busy);
	EXPECT(simDeInitCalls.empty());
	EXPECT(i2c.State() == IAdapter::PeripheryState::initialized);
}


// The hooks run in order: the before-hook while the instance is still configured, the after-hook once the reset is done.
void TestHooksRunInOrder() {
	ResetCase();
	simDeInitCalls.clear();
	I2cProbeG0 i2c(&regs, 16000000);
	MasterAt(i2c);
	size_t resetsSeenByBeforeHook = 99;
	size_t resetsSeenByAfterHook = 99;
	i2c.beforePeripheryDeinitialization = [&]() -> ResultStatus {
		resetsSeenByBeforeHook = simDeInitCalls.size();
		return ResultStatus::ok;
	};
	i2c.afterPeripheryDeinitialization = [&]() -> ResultStatus {
		resetsSeenByAfterHook = simDeInitCalls.size();
		return ResultStatus::ok;
	};

	EXPECT(i2c.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(resetsSeenByBeforeHook, 0);
	EXPECT_EQ(resetsSeenByAfterHook, 1);
}


// Every operation that returns a status returns noInit, and touches no register, after Deinitialization().
void TestOperationsReturnNoInitAfterDeinitialization() {
	ResetCase();
	simMasterAuto = true;
	simAckDevices = { 0x50 };
	I2cProbeG0 i2c(&regs, 16000000);
	MasterAt(i2c);
	EXPECT(i2c.Deinitialization() == ResultStatus::ok);
	simCr2Writes.clear();

	uint8 buffer[2] = { 0, 0 };
	uint8 list[4] = { 0, 0, 0, 0 };
	EXPECT(i2c.CheckDevice(0x50, 1) == ResultStatus::noInit);
	EXPECT(i2c.CheckDeviceAsync(0x50, 1) == ResultStatus::noInit);
	EXPECT(i2c.Scan(list, 4).Error() == ResultStatus::noInit);
	EXPECT(i2c.ScanAsync(list, 4).Error() == ResultStatus::noInit);
	EXPECT(i2c.WriteByteArray(0x50, 0x05, 1, buffer, 2) == ResultStatus::noInit);
	EXPECT(i2c.ReadByteArray(0x50, 0x05, 1, buffer, 2) == ResultStatus::noInit);
	EXPECT(i2c.WriteByteArrayAsync(0x50, 0x05, 1, buffer, 2) == ResultStatus::noInit);
	EXPECT(i2c.ReadByteArrayAsync(0x50, 0x05, 1, buffer, 2) == ResultStatus::noInit);
	EXPECT(i2c.Await() == ResultStatus::noInit);
	EXPECT(simCr2Writes.empty());
	EXPECT_EQ(regs.CR1, 0);
}


// A failing SetParameters() keeps the state deinitialized. A configuration that succeeds makes the operations work again.
void TestSetParametersRestoresOperations() {
	ResetCase();
	simMasterAuto = true;
	simAckDevices = { 0x50 };
	I2cProbeG0 i2c(&regs, 16000000);
	MasterAt(i2c);
	EXPECT(i2c.Deinitialization() == ResultStatus::ok);

	I2cAdapterG0::Parameters refused;
	refused.speed = I2cAdapterG0::Speed::FastPlus;
	refused.mode = I2cAdapterG0::Mode::Master;
	EXPECT(i2c.SetParameters(refused) == ResultStatus::notSupported);
	EXPECT(i2c.State() == IAdapter::PeripheryState::deinitialized);

	I2cAdapterG0::Parameters params;
	params.speed = I2cAdapterG0::Speed::Standard;
	params.mode = I2cAdapterG0::Mode::Master;
	EXPECT(i2c.SetParameters(params) == ResultStatus::ok);
	EXPECT(i2c.State() == IAdapter::PeripheryState::initialized);

	static uint8 data[2] = { 7, 8 };
	EXPECT(i2c.WriteByteArray(0x50, 0x05, 1, data, 2) == ResultStatus::ok);
	EXPECT(simWritten.size() == 3);
}


// The destructor turns off only an instance that was initialized and is not deinitialized yet.
void TestDestructorTurnsOffOnlyAnInitializedInstance() {
	ResetCase();
	simDeInitCalls.clear();
	{
		I2cAdapterG0 neverInitialized(&regs, 16000000);
	}
	EXPECT(simDeInitCalls.empty());

	{
		I2cAdapterG0 initialized(&regs, 16000000);
		MasterAt(initialized);
	}
	EXPECT_EQ(simDeInitCalls.size(), 1);

	{
		I2cAdapterG0 deinitialized(&regs, 16000000);
		MasterAt(deinitialized);
		deinitialized.Deinitialization();
	}
	EXPECT_EQ(simDeInitCalls.size(), 2);
}


void TestWriteLongerThan255UsesReload() {
	ResetCase();
	simMasterAuto = true;
	simAckDevices = { 0x50 };
	I2cAdapterG0 adapter(&regs, 16000000);
	MasterAt(adapter);

	static uint8 data[600];
	for (uint32 i = 0; i < 600; i++) {
		data[i] = static_cast<uint8>(i);
	}

	EXPECT(adapter.WriteByteArray(0x50, 0x05, 1, data, 600) == ResultStatus::ok);
	EXPECT_EQ(simWritten.size(), 601);
	EXPECT_EQ(simCr2Writes.size(), 3);
	EXPECT(simCr2Writes.size() == 3 && NBytesOf(simCr2Writes[2]) == 91);
}


// The G0 analog filter delay tAF is the STM32G071 datasheet value: 50 ns to 260 ns. The bus limits are in I2cV2TimingSpec.h.
const std::int64_t G0AnalogMinNs = 50;
const std::int64_t G0AnalogMaxNs = 260;


void TestTimingMeetsBusLimitsAcrossClocks() {
	const uint32 digitalValues[3] = { 0, 3, 15 };
	int supported = 0;

	for (uint32 mhz = 4; mhz <= 170; mhz++) {
		for (int fast = 0; fast < 2; fast++) {
			for (int analog = 0; analog < 2; analog++) {
				for (uint32 digital : digitalValues) {
					ResetCase();
					uint32 clockHz = mhz * 1000000U;
					I2cAdapterG0 adapter(&regs, clockHz);
					I2cAdapterG0::Speed speed = fast ? I2cAdapterG0::Speed::Fast : I2cAdapterG0::Speed::Standard;
					uint32 speedHz = fast ? 400000U : 100000U;
					const I2CV2BusSpec &spec = fast ? I2CV2FastSpec : I2CV2StandardSpec;

					I2cAdapterG0::Parameters params;
					params.speed = speed;
					params.mode = I2cAdapterG0::Mode::Master;
					params.analogFilter = analog != 0;
					params.digitalFilter = static_cast<uint8>(digital);
					ResultStatus status = adapter.SetParameters(params);
					if (status == ResultStatus::ok) {
						supported++;
						const char* failure = I2CV2TimingFailure(simInitTiming, clockHz, speedHz, analog != 0, digital, G0AnalogMinNs, G0AnalogMaxNs, spec, true);
						if (failure != nullptr) {
							failureCount++;
							std::fprintf(stderr, "TestI2CAdapterG0.cpp: %llu MHz, %s, analog %d, digital %llu: %s (TIMINGR 0x%08llX)\n",
								static_cast<unsigned long long>(mhz), fast ? "Fast" : "Standard", analog, static_cast<unsigned long long>(digital), failure, static_cast<unsigned long long>(simInitTiming));
						}
					} else {
						EXPECT(status == ResultStatus::notSupported);
						EXPECT(I2CV2SdadelHasNoValue(clockHz, analog != 0, digital, G0AnalogMinNs, G0AnalogMaxNs, spec));
					}
				}
			}
		}
	}

	EXPECT(supported > 0);
}


void TestEightMegahertzIsComputed() {
	ResetCase();
	I2cAdapterG0 adapter(&regs, 8000000);

	I2cAdapterG0::Parameters params;
	params.speed = I2cAdapterG0::Speed::Standard;
	EXPECT(adapter.SetParameters(params) == ResultStatus::ok);
	EXPECT(I2CV2TimingFailure(simInitTiming, 8000000, 100000, false, 0, G0AnalogMinNs, G0AnalogMaxNs, I2CV2StandardSpec, true) == nullptr);
}


void TestFastPlusIsNotSupported() {
	ResetCase();
	I2cAdapterG0 adapter(&regs, 16000000);

	I2cAdapterG0::Parameters params;
	params.speed = I2cAdapterG0::Speed::FastPlus;
	EXPECT(adapter.SetParameters(params) == ResultStatus::notSupported);
}


void TestAnalogFilterFollowsParameters() {
	ResetCase();
	I2cAdapterG0 adapter(&regs, 16000000);

	I2cAdapterG0::Parameters params;
	params.speed = I2cAdapterG0::Speed::Standard;
	params.analogFilter = false;
	EXPECT(adapter.SetParameters(params) == ResultStatus::ok);
	EXPECT_EQ(simInitAnalogFilter, LL_I2C_ANALOGFILTER_DISABLE);

	params.analogFilter = true;
	EXPECT(adapter.SetParameters(params) == ResultStatus::ok);
	EXPECT_EQ(simInitAnalogFilter, LL_I2C_ANALOGFILTER_ENABLE);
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
	TestBusErrorDuringWriteThenStopGivesErrorOnly();
	TestStopFromThreadMidWriteResetsPe();
	TestTimingMeetsBusLimitsAcrossClocks();
	TestEightMegahertzIsComputed();
	TestFastPlusIsNotSupported();
	TestAnalogFilterFollowsParameters();
	TestBlockingReadWithTwoByteRegisterRepeatsStart();
	TestWriteLongerThan255UsesReload();
	TestDeinitializationEndsTransfersBeforeItsReset();
	TestFailingBeforeHookLeavesInstanceAlone();
	TestHooksRunInOrder();
	TestOperationsReturnNoInitAfterDeinitialization();
	TestSetParametersRestoresOperations();
	TestDestructorTurnsOffOnlyAnInitializedInstance();

	if (failureCount != 0) {
		std::fprintf(stderr, "%d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("all G0 I2C checks passed\n");
	return 0;
}
