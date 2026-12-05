#include <VHAL.h>
#include <Stm32G4I2cSim.h>
#include <Adapter/Port/STM32/G4/I2CAdapterG4.h>
#include <cstdio>
#include <vector>


// Host tests of the G4 I2C slave: the own address that Init and StartSlaveListen program, the write and the read transactions with
// their callbacks, the refusal of another address, and the error path that aborts a transfer. The register model is in
// shim/Stm32G4I2cSim.h. The test sets ISR before each interrupt, so every step of a transaction is fixed.
// The G0 slave runs the same cases through the same model (Periphery/Adapter/Port/STM32/G0/.test).


namespace {


int failureCount = 0;

I2C_TypeDef regs;
std::vector<I2CAdapterG4::Error> errors;
std::vector<bool> addressMatches;
std::vector<uint8> received;
std::vector<bool> stops;
int endTransferCount = 0;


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
	regs.CR2 = 0;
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


void WireCallbacks(I2CAdapterG4 &adapter) {
	adapter.onError = [](I2CAdapterG4::Error error) {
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


void ListenAt(I2CAdapterG4 &adapter, uint8 address) {
	I2CAdapterG4::Parameters params;
	params.speed = I2CAdapterG4::Speed::Standard;
	params.mode = I2CAdapterG4::Mode::Slave;
	params.slaveAddress = address;
	EXPECT(adapter.SetParameters(params) == ResultStatus::ok);
	EXPECT(adapter.SetSlaveLiisten(true) == ResultStatus::ok);
}


void TestOwnAddressIsInBitsSevenToOne() {
	ResetCase();
	I2CAdapterG4 adapter(&regs, 16000000);
	ListenAt(adapter, 0x50);

	// The 7-bit address goes to OA1 (bits 7:1), and OA1EN enables it.
	EXPECT_EQ(simInitOwnAddress1, 0xA0);
	EXPECT_EQ(regs.OAR1 & I2C_OAR1_OA1, 0xA0);
	EXPECT(regs.OAR1 & I2C_OAR1_OA1EN);
}


void TestWriteTransactionCallbacks() {
	ResetCase();
	I2CAdapterG4 adapter(&regs, 16000000);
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
	I2CAdapterG4 adapter(&regs, 16000000);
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
	I2CAdapterG4 adapter(&regs, 16000000);
	WireCallbacks(adapter);
	ListenAt(adapter, 0x50);

	regs.ISR = AddressMatchIsr(0x51, false);
	adapter.IrqHandler();
	EXPECT(errors.size() == 1 && errors[0] == I2CAdapterG4::Error::SlaveAddressMatch);
	EXPECT(addressMatches.empty());
	EXPECT((regs.ISR & I2C_ISR_ADDR) == 0);
}


void TestBusErrorAbortsTransferAndServesNext() {
	ResetCase();
	I2CAdapterG4 adapter(&regs, 16000000);
	WireCallbacks(adapter);
	ListenAt(adapter, 0x50);

	regs.ISR = AddressMatchIsr(0x50, false);
	adapter.IrqHandler();

	regs.ISR = I2C_ISR_BERR;
	adapter.IrqHandler();
	EXPECT(errors.size() == 1 && errors[0] == I2CAdapterG4::Error::MisplacedStartStop);
	EXPECT((regs.ISR & I2C_ISR_BERR) == 0);
	EXPECT((regs.CR1 & (I2C_CR1_TXIE | I2C_CR1_RXIE)) == 0);

	regs.ISR = AddressMatchIsr(0x50, true);
	adapter.IrqHandler();
	EXPECT(addressMatches.size() == 2 && addressMatches[1] == true);
}


void TestArbitrationLossAndOverrunAbort() {
	ResetCase();
	I2CAdapterG4 adapter(&regs, 16000000);
	WireCallbacks(adapter);
	ListenAt(adapter, 0x50);

	regs.ISR = I2C_ISR_ARLO;
	adapter.IrqHandler();
	EXPECT(errors.size() == 1 && errors[0] == I2CAdapterG4::Error::ArbitrationLost);
	EXPECT((regs.ISR & I2C_ISR_ARLO) == 0);

	regs.ISR = I2C_ISR_OVR;
	adapter.IrqHandler();
	EXPECT(errors.size() == 2 && errors[1] == I2CAdapterG4::Error::OverUnderRun);
	EXPECT((regs.ISR & I2C_ISR_OVR) == 0);
}


}


int main() {
	TestOwnAddressIsInBitsSevenToOne();
	TestWriteTransactionCallbacks();
	TestReadTransactionCallbacks();
	TestAddressForAnotherDeviceIsRefused();
	TestBusErrorAbortsTransferAndServesNext();
	TestArbitrationLossAndOverrunAbort();

	if (failureCount != 0) {
		std::fprintf(stderr, "%d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("all G4 I2C checks passed\n");
	return 0;
}
