#include <VHAL.h>
#include <Stm32G4I2cSim.h>
#include <Adapter/Port/STM32/G0/I2CAdapterG0.h>
#include <cstdio>
#include <vector>


// Host tests of the G0 I2C slave, on the same I2C v2 register model as the G4 (G4/.test/shim). The cases are the G4 slave cases:
// the own address on the wire, the write and read callbacks, STOP, the refusal of another address, and the abort on a bus error,
// arbitration loss and overrun. The G0 also checks the timing and the analog filter the parameters ask for, and refuses a kernel
// clock the timing values are not for. The test sets ISR before each interrupt, so every step of a transaction is fixed.


namespace {


int failureCount = 0;

I2C_TypeDef regs;
std::vector<I2CAdapterG0::Error> errors;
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


void WireCallbacks(I2CAdapterG0 &adapter) {
	adapter.onError = [](I2CAdapterG0::Error error) {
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


void ListenAt(I2CAdapterG0 &adapter, uint8 address) {
	I2CAdapterG0::Parameters params;
	params.speed = I2CAdapterG0::Speed::Standard;
	params.mode = I2CAdapterG0::Mode::Slave;
	params.slaveAddress = address;
	EXPECT(adapter.SetParameters(params) == ResultStatus::ok);
	EXPECT(adapter.SetSlaveLiisten(true) == ResultStatus::ok);
}


void TestOwnAddressIsInBitsSevenToOne() {
	ResetCase();
	I2CAdapterG0 adapter(&regs, 16000000);
	ListenAt(adapter, 0x50);

	// The 7-bit address goes to OA1 (bits 7:1), and OA1EN enables it. An unshifted address answers the wrong address.
	EXPECT_EQ(simInitOwnAddress1, 0xA0);
	EXPECT_EQ(regs.OAR1 & I2C_OAR1_OA1, 0xA0);
	EXPECT(regs.OAR1 & I2C_OAR1_OA1EN);
}


void TestWriteTransactionCallbacks() {
	ResetCase();
	I2CAdapterG0 adapter(&regs, 16000000);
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
	I2CAdapterG0 adapter(&regs, 16000000);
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
	I2CAdapterG0 adapter(&regs, 16000000);
	WireCallbacks(adapter);
	ListenAt(adapter, 0x50);

	regs.ISR = AddressMatchIsr(0x51, false);
	adapter.IrqHandler();
	EXPECT(errors.size() == 1 && errors[0] == I2CAdapterG0::Error::SlaveAddressMatch);
	EXPECT(addressMatches.empty());
	EXPECT((regs.ISR & I2C_ISR_ADDR) == 0);
}


void TestBusErrorAbortsTransferAndServesNext() {
	ResetCase();
	I2CAdapterG0 adapter(&regs, 16000000);
	WireCallbacks(adapter);
	ListenAt(adapter, 0x50);

	regs.ISR = AddressMatchIsr(0x50, false);
	adapter.IrqHandler();

	regs.ISR = I2C_ISR_BERR;
	adapter.IrqHandler();
	EXPECT(errors.size() == 1 && errors[0] == I2CAdapterG0::Error::MisplacedStartStop);
	EXPECT((regs.ISR & I2C_ISR_BERR) == 0);
	EXPECT((regs.CR1 & (I2C_CR1_TXIE | I2C_CR1_RXIE)) == 0);

	regs.ISR = AddressMatchIsr(0x50, true);
	adapter.IrqHandler();
	EXPECT(addressMatches.size() == 2 && addressMatches[1] == true);
}


void TestArbitrationLossAndOverrunAbort() {
	ResetCase();
	I2CAdapterG0 adapter(&regs, 16000000);
	WireCallbacks(adapter);
	ListenAt(adapter, 0x50);

	regs.ISR = I2C_ISR_ARLO;
	adapter.IrqHandler();
	EXPECT(errors.size() == 1 && errors[0] == I2CAdapterG0::Error::ArbitrationLost);
	EXPECT((regs.ISR & I2C_ISR_ARLO) == 0);

	regs.ISR = I2C_ISR_OVR;
	adapter.IrqHandler();
	EXPECT(errors.size() == 2 && errors[1] == I2CAdapterG0::Error::OverUnderRun);
	EXPECT((regs.ISR & I2C_ISR_OVR) == 0);
}


void MasterAt(I2CAdapterG0 &adapter) {
	I2CAdapterG0::Parameters params;
	params.speed = I2CAdapterG0::Speed::Standard;
	params.mode = I2CAdapterG0::Mode::Master;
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
	I2CAdapterG0 adapter(&regs, 16000000);
	MasterAt(adapter);

	uint8 out[2] = { 0, 0 };
	EXPECT(adapter.ReadByteArray(0x50, 0x1234, 2, out, 2) == ResultStatus::ok);
	EXPECT(out[0] == 0x11 && out[1] == 0x22);
	EXPECT(simWritten.size() == 2 && simWritten[0] == 0x12 && simWritten[1] == 0x34);
	EXPECT_EQ(simCr2Writes.size(), 2);
	EXPECT(simCr2Writes.size() == 2 && (simCr2Writes[1] & I2C_CR2_RD_WRN) != 0);
}


void TestWriteLongerThan255UsesReload() {
	ResetCase();
	simMasterAuto = true;
	simAckDevices = { 0x50 };
	I2CAdapterG0 adapter(&regs, 16000000);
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


void TestTimingIsTheSixteenMegahertzTable() {
	ResetCase();
	I2CAdapterG0 adapter(&regs, 16000000);

	I2CAdapterG0::Parameters params;
	params.speed = I2CAdapterG0::Speed::Standard;
	EXPECT(adapter.SetParameters(params) == ResultStatus::ok);
	EXPECT_EQ(simInitTiming, 0x00324F4F);

	params.speed = I2CAdapterG0::Speed::Fast;
	EXPECT(adapter.SetParameters(params) == ResultStatus::ok);
	EXPECT_EQ(simInitTiming, 0x00320D19);
}


void TestOtherKernelClockIsNotSupported() {
	ResetCase();
	I2CAdapterG0 adapter(&regs, 8000000);

	I2CAdapterG0::Parameters params;
	params.speed = I2CAdapterG0::Speed::Standard;
	EXPECT(adapter.SetParameters(params) == ResultStatus::notSupported);
}


void TestAnalogFilterFollowsParameters() {
	ResetCase();
	I2CAdapterG0 adapter(&regs, 16000000);

	I2CAdapterG0::Parameters params;
	params.speed = I2CAdapterG0::Speed::Standard;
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
	TestTimingIsTheSixteenMegahertzTable();
	TestOtherKernelClockIsNotSupported();
	TestAnalogFilterFollowsParameters();
	TestBlockingReadWithTwoByteRegisterRepeatsStart();
	TestWriteLongerThan255UsesReload();

	if (failureCount != 0) {
		std::fprintf(stderr, "%d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("all G0 I2C checks passed\n");
	return 0;
}
