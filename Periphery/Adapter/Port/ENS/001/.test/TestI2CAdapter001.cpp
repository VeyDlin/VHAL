#include <VHAL.h>
#include <Ens001Sim.h>
#include <VhalCheck.h>
#include <Adapter/Port/ENS/001/I2CAdapter001.h>


namespace {


void ResetRegisters() {
	simI2c0 = {};
	simI2c1 = {};
	simSyscon = {};
}


// Exposes the parameters the block has stored, and the state of its transfer.
class I2CProbe : public I2CAdapter001 {
public:
	using I2CAdapter001::I2CAdapter001;

	Mode StoredMode() const {
		return parameters.mode;
	}

	ResultStatus State() const {
		return state;
	}
};


// A master configuration initializes the block: the peripheral is enabled and the acknowledge is on.
void TestMasterConfigurationEnablesPeripheral() {
	ResetRegisters();
	I2CAdapter001 i2c(CMSDK_I2C0, 48000000);
	I2CAdapter001::Parameters parameters;

	VHAL_CHECK(i2c.SetParameters(parameters) == ResultStatus::ok);
	VHAL_CHECK(simI2c0.I2C_CR1 & (1 << 0));
	VHAL_CHECK(simI2c0.I2C_CR1 & (1 << 5));
}


// Slave mode is refused with a status before the block is touched, and the refused mode is not stored: a stored slave mode
// would route the block's events to the slave path, which does not handle them.
void TestSlaveModeIsRefused() {
	ResetRegisters();
	I2CProbe i2c(CMSDK_I2C0, 48000000);
	I2CProbe::Parameters parameters;
	parameters.mode = I2CProbe::Mode::Slave;

	VHAL_CHECK(i2c.SetParameters(parameters) == ResultStatus::notSupported);
	VHAL_CHECK(i2c.StoredMode() == I2CProbe::Mode::Master);
	VHAL_CHECK_EQ(simSyscon.APB_CLKEN, 0);
	VHAL_CHECK_EQ(simI2c0.I2C_CR1, 0);
}


// Deinitialization turns the peripheral and its event, error and buffer interrupts off. The clock gate stays on, because the BSP
// owns the clock. The speed field and the other instance are left as they were, and no STOP is generated without a transfer.
void TestDeinitializationTurnsPeripheralOff() {
	ResetRegisters();
	I2CAdapter001 i2c(CMSDK_I2C0, 48000000);
	VHAL_CHECK(i2c.SetParameters({}) == ResultStatus::ok);
	simI2c0.I2C_CR2 |= (1 << 6) | (1 << 7) | (1 << 8);
	uint32 speedSelection = simI2c0.I2C_CR2 & 0x3F;
	simI2c1.I2C_CR1 = (1 << 0) | (1 << 5);

	VHAL_CHECK(i2c.Deinitialization() == ResultStatus::ok);
	VHAL_CHECK_EQ(simI2c0.I2C_CR1 & (1 << 0), 0);
	VHAL_CHECK_EQ(simI2c0.I2C_CR1 & (1 << 4), 0);
	VHAL_CHECK_EQ(simI2c0.I2C_CR2 & ((1 << 6) | (1 << 7) | (1 << 8)), 0);
	VHAL_CHECK_EQ(simI2c0.I2C_CR2 & 0x3F, speedSelection);
	VHAL_CHECK_EQ(simSyscon.APB_CLKEN & (1 << 4), 1 << 4);
	VHAL_CHECK_EQ(simI2c1.I2C_CR1, (1 << 0) | (1 << 5));
}


// Deinitialization ends a running asynchronous transfer: a STOP is generated, its interrupts are disabled, and its state is
// ready again.
void TestDeinitializationEndsAsyncTransfer() {
	ResetRegisters();
	I2CProbe i2c(CMSDK_I2C0, 48000000);
	VHAL_CHECK(i2c.SetParameters({}) == ResultStatus::ok);
	uint8 data[1] = { 0x55 };
	VHAL_CHECK(i2c.WriteByteArrayAsync(0x50, 0x10, 1, data, 1) == ResultStatus::ok);
	VHAL_CHECK(i2c.State() == ResultStatus::busy);

	VHAL_CHECK(i2c.Deinitialization() == ResultStatus::ok);
	VHAL_CHECK(simI2c0.I2C_CR1 & (1 << 4));
	VHAL_CHECK_EQ(simI2c0.I2C_CR2 & ((1 << 6) | (1 << 7) | (1 << 8)), 0);
	VHAL_CHECK(i2c.State() == ResultStatus::ready);
}


// After Deinitialization every operation that returns a status refuses with noInit and writes no register. A following
// SetParameters works again. The status bits are set so that a transfer which still ran would end, and not poll forever.
void TestDeinitializedRefusesAndRestores() {
	ResetRegisters();
	I2CProbe i2c(CMSDK_I2C0, 48000000);
	VHAL_CHECK(i2c.SetParameters({}) == ResultStatus::ok);
	VHAL_CHECK(i2c.Deinitialization() == ResultStatus::ok);
	simI2c0.I2C_STS = (1 << 0) | (1 << 1) | (1 << 2) | (1 << 5) | (1 << 6);
	uint32 control1 = simI2c0.I2C_CR1;
	uint32 control2 = simI2c0.I2C_CR2;
	uint8 data[1] = { 0x55 };
	uint8 readData[1] = { 0 };

	VHAL_CHECK(i2c.CheckDevice(0x50, 1) == ResultStatus::noInit);
	VHAL_CHECK(i2c.CheckDeviceAsync(0x50, 1) == ResultStatus::noInit);
	Result<uint8> scan = i2c.Scan(readData, 1);
	VHAL_CHECK(scan.IsErr() && scan.Error() == ResultStatus::noInit);
	Result<uint8> scanAsync = i2c.ScanAsync(readData, 1);
	VHAL_CHECK(scanAsync.IsErr() && scanAsync.Error() == ResultStatus::noInit);
	VHAL_CHECK(i2c.WriteByteArray(0x50, 0x10, 1, data, 1) == ResultStatus::noInit);
	VHAL_CHECK(i2c.ReadByteArray(0x50, 0x10, 1, readData, 1) == ResultStatus::noInit);
	VHAL_CHECK(i2c.WriteByteArrayAsync(0x50, 0x10, 1, data, 1) == ResultStatus::noInit);
	VHAL_CHECK(i2c.ReadByteArrayAsync(0x50, 0x10, 1, readData, 1) == ResultStatus::noInit);
	VHAL_CHECK(i2c.Await() == ResultStatus::noInit);
	VHAL_CHECK_EQ(simI2c0.I2C_CR1, control1);
	VHAL_CHECK_EQ(simI2c0.I2C_CR2, control2);
	VHAL_CHECK_EQ(simI2c0.I2C_DR, 0);

	VHAL_CHECK(i2c.SetParameters({}) == ResultStatus::ok);
	VHAL_CHECK(i2c.WriteByteArray(0x50, 0x10, 1, data, 1) == ResultStatus::ok);
	VHAL_CHECK_EQ(simI2c0.I2C_DR, 0x55);
}


// A before-hook that refuses stops Deinitialization with its status and changes nothing: the peripheral and its interrupts stay
// on, and the state stays initialized.
void TestFailingBeforeHookChangesNothing() {
	ResetRegisters();
	I2CProbe i2c(CMSDK_I2C0, 48000000);
	VHAL_CHECK(i2c.SetParameters({}) == ResultStatus::ok);
	simI2c0.I2C_CR2 |= (1 << 7);
	uint32 control1 = simI2c0.I2C_CR1;
	uint32 control2 = simI2c0.I2C_CR2;
	i2c.beforePeripheryDeinitialization = []() -> ResultStatus { return ResultStatus::busy; };

	VHAL_CHECK(i2c.Deinitialization() == ResultStatus::busy);
	VHAL_CHECK_EQ(simI2c0.I2C_CR1, control1);
	VHAL_CHECK_EQ(simI2c0.I2C_CR2, control2);
	VHAL_CHECK(i2c.CheckDevice(0x50, 1) == ResultStatus::notSupported);
}


// The hooks run in order: the before-hook, then the port's part (the peripheral is already off when the after-hook runs), then the
// after-hook.
void TestHooksRunInOrder() {
	ResetRegisters();
	I2CAdapter001 i2c(CMSDK_I2C0, 48000000);
	VHAL_CHECK(i2c.SetParameters({}) == ResultStatus::ok);
	// The hooks write into one trail, which the lambdas capture by reference: a Callback::Function holds two pointers' worth of state.
	struct HookTrail {
		int step = 0;
		int beforeStep = 0;
		int afterStep = 0;
		uint32 peripheralAtAfter = 1;
	};
	HookTrail trail;
	int& beforeStep = trail.beforeStep;
	int& afterStep = trail.afterStep;
	uint32& peripheralAtAfter = trail.peripheralAtAfter;
	i2c.beforePeripheryDeinitialization = [&trail]() -> ResultStatus { trail.beforeStep = ++trail.step; return ResultStatus::ok; };
	i2c.afterPeripheryDeinitialization = [&trail]() -> ResultStatus {
		trail.afterStep = ++trail.step;
		trail.peripheralAtAfter = simI2c0.I2C_CR1 & (1 << 0);
		return ResultStatus::ok;
	};

	VHAL_CHECK(i2c.Deinitialization() == ResultStatus::ok);
	VHAL_CHECK_EQ(beforeStep, 1);
	VHAL_CHECK_EQ(afterStep, 2);
	VHAL_CHECK_EQ(peripheralAtAfter, 0);
}


// An initialized adapter turns the peripheral off when it is destroyed.
void TestDestructorTurnsInitializedPeripheralOff() {
	ResetRegisters();
	{
		I2CAdapter001 i2c(CMSDK_I2C0, 48000000);
		VHAL_CHECK(i2c.SetParameters({}) == ResultStatus::ok);
	}

	VHAL_CHECK_EQ(simI2c0.I2C_CR1 & (1 << 0), 0);
}


// An adapter that was never initialized leaves the peripheral as it finds it when it is destroyed.
void TestDestructorLeavesNeverInitializedPeripheral() {
	ResetRegisters();
	{
		I2CAdapter001 i2c(CMSDK_I2C0, 48000000);
		simI2c0.I2C_CR1 = (1 << 0);
	}

	VHAL_CHECK_EQ(simI2c0.I2C_CR1 & (1 << 0), 1 << 0);
}


}


int main() {
	TestMasterConfigurationEnablesPeripheral();
	TestSlaveModeIsRefused();
	TestDeinitializationTurnsPeripheralOff();
	TestDeinitializationEndsAsyncTransfer();
	TestDeinitializedRefusesAndRestores();
	TestFailingBeforeHookChangesNothing();
	TestHooksRunInOrder();
	TestDestructorTurnsInitializedPeripheralOff();
	TestDestructorLeavesNeverInitializedPeripheral();

	return VhalCheck::Finish("TestI2CAdapter001");
}
