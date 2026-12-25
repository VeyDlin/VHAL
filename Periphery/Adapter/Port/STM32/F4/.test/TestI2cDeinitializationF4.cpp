#include <VHAL.h>
#include <Stm32F4I2cSim.h>
#include <Adapter/Port/STM32/F4/I2cAdapterF4.h>
#include <cstdio>
#include <vector>


// Host tests of the F4 I2C Deinitialization(). The register model and the LL_I2C_DeInit record are in shim/Stm32F4I2cSim.h.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestI2cDeinitializationF4.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)


I2C_TypeDef regs;
I2C_TypeDef otherRegs;


void ResetCase() {
	SimResetModel();
	simI2cDeInitCalls.clear();
	simI2cDeInitFails = false;
	regs.CR1 = 0;
	regs.CR2 = 0;
	regs.SR1 = 0;
	regs.SR2 = 0;
	otherRegs.CR1 = 0;
	otherRegs.CR2 = 0;
}


// Every operation that returns a status, as the caller reaches it: the contract's wrappers and the port's own overrides.
void ExpectAllOperationsRefused(I2cAdapterF4& i2c) {
	uint8 device = 0x50;
	uint8 address = 0x10;
	uint8 data = 0x55;
	uint8 buffer[2] = { 0, 0 };
	uint8 list[2] = { 0, 0 };
	uint8 received = 0;

	EXPECT(i2c.Write(device, address, data) == ResultStatus::noInit);
	EXPECT(i2c.WriteArray(device, address, buffer, 2) == ResultStatus::noInit);
	EXPECT(i2c.ReadArray(device, address, buffer, 2) == ResultStatus::noInit);
	EXPECT(i2c.Read<uint8>(device, address).Error() == ResultStatus::noInit);
	EXPECT(i2c.WriteAsync(device, address, data) == ResultStatus::noInit);
	EXPECT(i2c.WriteArrayAsync(device, address, buffer, 2) == ResultStatus::noInit);
	EXPECT(i2c.ReadArrayAsync(device, address, buffer, 2) == ResultStatus::noInit);
	EXPECT(i2c.ReadAsync(device, address, received) == ResultStatus::noInit);
	EXPECT(i2c.Await() == ResultStatus::noInit);
	EXPECT(i2c.SetSlaveListen(true) == ResultStatus::noInit);
	EXPECT(i2c.CheckDevice(device, 1) == ResultStatus::noInit);
	EXPECT(i2c.CheckDeviceAsync(device, 1) == ResultStatus::noInit);
	EXPECT(i2c.Scan(list, 2).Error() == ResultStatus::noInit);
	EXPECT(i2c.ScanAsync(list, 2).Error() == ResultStatus::noInit);
	EXPECT(i2c.StartSlaveListen() == ResultStatus::noInit);
	EXPECT(i2c.StopSlaveListen() == ResultStatus::noInit);
	EXPECT(i2c.ResetPeripheral() == ResultStatus::noInit);
}


// The call resets the adapter's own instance, and only that one: the register of the other I2C keeps its value.
void TestDeinitializationResetsOwnInstanceOnly() {
	ResetCase();
	I2cAdapterF4 i2c(&regs, 42000000);

	EXPECT(i2c.SetParameters(I2cAdapterF4::Parameters{}) == ResultStatus::ok);
	regs.CR2 = I2C_CR2_ITEVTEN;
	otherRegs.CR2 = I2C_CR2_ITEVTEN;

	EXPECT(i2c.Deinitialization() == ResultStatus::ok);
	EXPECT(simI2cDeInitCalls.size() == 1);
	EXPECT(simI2cDeInitCalls.size() == 1 && simI2cDeInitCalls[0] == &regs);
	EXPECT(regs.CR1 == 0);
	EXPECT(regs.CR2 == 0);
	EXPECT(otherRegs.CR2 == I2C_CR2_ITEVTEN);
}


// After the call, every operation that returns a status returns noInit. A following SetParameters() brings the port back.
void TestOperationsRefusedUntilSetParameters() {
	ResetCase();
	I2cAdapterF4 i2c(&regs, 42000000);

	EXPECT(i2c.SetParameters(I2cAdapterF4::Parameters{}) == ResultStatus::ok);
	EXPECT(i2c.Deinitialization() == ResultStatus::ok);
	ExpectAllOperationsRefused(i2c);

	simAutoAck = true;
	simAckDevices = { 0x50 };
	EXPECT(i2c.SetParameters(I2cAdapterF4::Parameters{}) == ResultStatus::ok);
	uint8 list[8] = { 0 };
	Result<uint8> found = i2c.Scan(list, 8);
	EXPECT(found.IsOk());
	EXPECT(found.Value() == 1);
	EXPECT(list[0] == 0x50);
}


// A transfer that is running when the call comes is ended with a STOP, and the state is ready after the next SetParameters().
void TestRunningTransferIsEndedWithStop() {
	ResetCase();
	I2cAdapterF4 i2c(&regs, 42000000);
	EXPECT(i2c.SetParameters(I2cAdapterF4::Parameters{}) == ResultStatus::ok);

	uint8 address = 0x10;
	uint8 data = 0x55;
	EXPECT(i2c.WriteAsync(0x50, address, data) == ResultStatus::ok);
	EXPECT(i2c.WriteAsync(0x50, address, data) == ResultStatus::busy);

	simStopCount = 0;
	EXPECT(i2c.Deinitialization() == ResultStatus::ok);
	EXPECT(simStopCount == 1);

	EXPECT(i2c.SetParameters(I2cAdapterF4::Parameters{}) == ResultStatus::ok);
	EXPECT(i2c.Await() == ResultStatus::ok);
}


// The hooks run in order: the before-hook first, with the peripheral still on, then the port's part, then the after-hook.
void TestHooksRunAroundThePortPart() {
	ResetCase();
	I2cAdapterF4 i2c(&regs, 42000000);
	EXPECT(i2c.SetParameters(I2cAdapterF4::Parameters{}) == ResultStatus::ok);

	std::vector<int> order;
	std::size_t callsAtBefore = 99;
	std::size_t callsAtAfter = 99;
	i2c.beforePeripheryDeinitialization = [&order, &callsAtBefore]() -> ResultStatus {
		order.push_back(1);
		callsAtBefore = simI2cDeInitCalls.size();
		return ResultStatus::ok;
	};
	i2c.afterPeripheryDeinitialization = [&order, &callsAtAfter]() -> ResultStatus {
		order.push_back(3);
		callsAtAfter = simI2cDeInitCalls.size();
		return ResultStatus::ok;
	};

	EXPECT(i2c.Deinitialization() == ResultStatus::ok);
	EXPECT(order.size() == 2 && order[0] == 1 && order[1] == 3);
	EXPECT(callsAtBefore == 0);
	EXPECT(callsAtAfter == 1);
}


// A before-hook that fails changes nothing: the status comes back, the register is kept, nothing is reset, and the port still works.
void TestFailingBeforeHookChangesNothing() {
	ResetCase();
	I2cAdapterF4 i2c(&regs, 42000000);
	EXPECT(i2c.SetParameters(I2cAdapterF4::Parameters{}) == ResultStatus::ok);
	uint32 cr2Before = regs.CR2;

	int afterCount = 0;
	i2c.beforePeripheryDeinitialization = []() -> ResultStatus {
		return ResultStatus::busy;
	};
	i2c.afterPeripheryDeinitialization = [&afterCount]() -> ResultStatus {
		afterCount++;
		return ResultStatus::ok;
	};

	EXPECT(i2c.Deinitialization() == ResultStatus::busy);
	EXPECT(simI2cDeInitCalls.empty());
	EXPECT(regs.CR2 == cr2Before);
	EXPECT(afterCount == 0);

	simAutoAck = true;
	simAckDevices = { 0x50 };
	uint8 list[8] = { 0 };
	EXPECT(i2c.Scan(list, 8).IsOk());
}


// When the LL reset returns ERROR, the call returns error, the after-hook does not run, and the port stays initialized.
void TestLlErrorLeavesStateAndAfterHookAlone() {
	ResetCase();
	I2cAdapterF4 i2c(&regs, 42000000);
	EXPECT(i2c.SetParameters(I2cAdapterF4::Parameters{}) == ResultStatus::ok);

	int afterCount = 0;
	i2c.afterPeripheryDeinitialization = [&afterCount]() -> ResultStatus {
		afterCount++;
		return ResultStatus::ok;
	};

	simI2cDeInitFails = true;
	EXPECT(i2c.Deinitialization() == ResultStatus::error);
	EXPECT(afterCount == 0);

	simAutoAck = true;
	simAckDevices = { 0x50 };
	uint8 list[8] = { 0 };
	EXPECT(i2c.Scan(list, 8).IsOk());
}


// A never-initialized adapter's destructor resets nothing. An initialized adapter's destructor resets its own instance.
// After an explicit Deinitialization() the destructor does not reset it again.
void TestDestructorTurnsOwnPeripheryOff() {
	ResetCase();
	{
		I2cAdapterF4 neverInitialized(&regs, 42000000);
	}
	EXPECT(simI2cDeInitCalls.empty());

	{
		I2cAdapterF4 initialized(&regs, 42000000);
		EXPECT(initialized.SetParameters(I2cAdapterF4::Parameters{}) == ResultStatus::ok);
	}
	EXPECT(simI2cDeInitCalls.size() == 1);
	EXPECT(simI2cDeInitCalls.size() == 1 && simI2cDeInitCalls[0] == &regs);

	simI2cDeInitCalls.clear();
	{
		I2cAdapterF4 deinitialized(&regs, 42000000);
		EXPECT(deinitialized.SetParameters(I2cAdapterF4::Parameters{}) == ResultStatus::ok);
		EXPECT(deinitialized.Deinitialization() == ResultStatus::ok);
		simI2cDeInitCalls.clear();
	}
	EXPECT(simI2cDeInitCalls.empty());
}


}


int main() {
	TestDeinitializationResetsOwnInstanceOnly();
	TestOperationsRefusedUntilSetParameters();
	TestRunningTransferIsEndedWithStop();
	TestHooksRunAroundThePortPart();
	TestFailingBeforeHookChangesNothing();
	TestLlErrorLeavesStateAndAfterHookAlone();
	TestDestructorTurnsOwnPeripheryOff();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestI2cDeinitializationF4: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestI2cDeinitializationF4: all checks passed\n");
	return 0;
}
