#include <VHAL.h>
#include <Stm32F1I2cSim.h>
#include <Adapter/Port/STM32/F1/I2CAdapterF1.h>
#include <cstdio>


// Host tests of the F1 I2C Deinitialization(). A transfer that runs is ended with a STOP and its interrupts are disabled, then
// LL_I2C_DeInit resets this instance through its own RCC reset bit. The other I2C is never touched. Every operation that returns
// a status refuses with noInit until SetParameters() runs again, and SetParameters() itself configures the port again.


namespace {


int failureCount = 0;


void Expect(bool condition, const char *expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestI2cDeinitializationF1.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)


// The interrupt enables of a transfer: the event, the buffer and the error interrupts.
constexpr uint32 transferInterruptBits = I2C_CR2_ITEVTEN | I2C_CR2_ITBUFEN | I2C_CR2_ITERREN;


// A line of the analog-filter recovery. It records the calls, so a refused recovery is seen as no call at all.
struct FakeLine {
	enum class Mode { Input, OpenDrain, AlternateOpenDrain };
	enum class Pull { None };
	enum class Speed { Low, Medium };

	struct Parameters {
		Mode mode = Mode::Input;
		Pull pull = Pull::None;
		Speed speed = Speed::Low;
	};

	int parameterCalls = 0;
	int stateCalls = 0;
	bool level = true;

	ResultStatus SetParameters(Parameters) {
		parameterCalls++;
		return ResultStatus::ok;
	}

	void SetState(bool state) {
		stateCalls++;
		level = state;
	}

	bool GetState() {
		return level;
	}
};


void ResetCase() {
	simI2cDeInitCalls.clear();
	simI2cDeInitFails = false;
}


I2CAdapterF1::Parameters Configured() {
	I2CAdapterF1::Parameters parameters;
	parameters.speed = I2CAdapterF1::Speed::Standard;
	return parameters;
}


// Only the instance of the port is reset, and the other I2C keeps its registers.
void TestDeinitializationResetsOnlyItsOwnInstance() {
	ResetCase();
	I2C_TypeDef portRegisters;
	I2C_TypeDef otherRegisters;
	I2CAdapterF1 i2c(&portRegisters, 36'000'000);
	I2CAdapterF1 other(&otherRegisters, 36'000'000);
	EXPECT(i2c.SetParameters(Configured()) == ResultStatus::ok);
	EXPECT(other.SetParameters(Configured()) == ResultStatus::ok);
	uint32 otherCr2Before = otherRegisters.CR2;

	EXPECT(i2c.Deinitialization() == ResultStatus::ok);
	EXPECT(simI2cDeInitCalls.size() == 1 && simI2cDeInitCalls[0].instance == &portRegisters);
	EXPECT(otherRegisters.CR2 == otherCr2Before);
}


// A transfer that runs is ended before the reset: a STOP is generated, and the interrupts are off when LL_I2C_DeInit runs.
void TestRunningTransferIsEndedBeforeTheReset() {
	ResetCase();
	I2C_TypeDef portRegisters;
	I2CAdapterF1 i2c(&portRegisters, 36'000'000);
	EXPECT(i2c.SetParameters(Configured()) == ResultStatus::ok);
	uint8 data[1] = { 0x55 };
	EXPECT(i2c.WriteByteArrayAsync(0x50, 0, 1, data, 1) == ResultStatus::ok);
	EXPECT((portRegisters.CR2 & transferInterruptBits) != 0);

	EXPECT(i2c.Deinitialization() == ResultStatus::ok);
	EXPECT(simI2cDeInitCalls.size() == 1 && (simI2cDeInitCalls[0].cr2AtCall & transferInterruptBits) == 0);
	EXPECT(simI2cDeInitCalls.size() == 1 && (simI2cDeInitCalls[0].cr1AtCall & I2C_CR1_STOP) != 0);
}


// Each operation that returns a status refuses with noInit after a deinitialization, and the recovery touches no pin.
void TestOperationsReturnNoInitAfterDeinitialization() {
	ResetCase();
	I2C_TypeDef portRegisters;
	I2CAdapterF1 i2c(&portRegisters, 36'000'000);
	EXPECT(i2c.SetParameters(Configured()) == ResultStatus::ok);
	EXPECT(i2c.Deinitialization() == ResultStatus::ok);
	uint8 data[1] = { 0 };
	FakeLine scl;
	FakeLine sda;

	EXPECT(i2c.CheckDevice(0x50, 1) == ResultStatus::noInit);
	EXPECT(i2c.CheckDeviceAsync(0x50, 1) == ResultStatus::noInit);
	EXPECT(i2c.Scan(data, 1).Error() == ResultStatus::noInit);
	EXPECT(i2c.ScanAsync(data, 1).Error() == ResultStatus::noInit);
	EXPECT(i2c.WriteByteArray(0x50, 0, 1, data, 1) == ResultStatus::noInit);
	EXPECT(i2c.ReadByteArray(0x50, 0, 1, data, 1) == ResultStatus::noInit);
	EXPECT(i2c.WriteByteArrayAsync(0x50, 0, 1, data, 1) == ResultStatus::noInit);
	EXPECT(i2c.ReadByteArrayAsync(0x50, 0, 1, data, 1) == ResultStatus::noInit);
	EXPECT(i2c.StartSlaveListen() == ResultStatus::noInit);
	EXPECT(i2c.StopSlaveListen() == ResultStatus::noInit);
	EXPECT(i2c.ResetPeripheral() == ResultStatus::noInit);
	EXPECT(i2c.RecoverBus(scl, sda) == ResultStatus::noInit);
	EXPECT(scl.parameterCalls == 0 && scl.stateCalls == 0);
	EXPECT(sda.parameterCalls == 0 && sda.stateCalls == 0);
}


// SetParameters() after a deinitialization configures the port again, and the operations answer with their own status.
void TestSetParametersAfterDeinitializationWorks() {
	ResetCase();
	I2C_TypeDef portRegisters;
	I2CAdapterF1 i2c(&portRegisters, 36'000'000);
	EXPECT(i2c.SetParameters(Configured()) == ResultStatus::ok);
	EXPECT(i2c.Deinitialization() == ResultStatus::ok);

	EXPECT(i2c.SetParameters(Configured()) == ResultStatus::ok);
	EXPECT(i2c.ResetPeripheral() == ResultStatus::ok);
	EXPECT(i2c.StartSlaveListen() == ResultStatus::notSupported);
}


// A failing before-hook changes nothing: no reset, no after-hook, and the port still works.
void TestBeforeHookFailureChangesNothing() {
	ResetCase();
	I2C_TypeDef portRegisters;
	I2CAdapterF1 i2c(&portRegisters, 36'000'000);
	EXPECT(i2c.SetParameters(Configured()) == ResultStatus::ok);
	int afterCalls = 0;
	i2c.beforePeripheryDeinitialization = []() -> ResultStatus {
		return ResultStatus::error;
	};
	i2c.afterPeripheryDeinitialization = [&afterCalls]() -> ResultStatus {
		afterCalls++;
		return ResultStatus::ok;
	};

	EXPECT(i2c.Deinitialization() == ResultStatus::error);
	EXPECT(simI2cDeInitCalls.empty());
	EXPECT(afterCalls == 0);
	EXPECT(i2c.ResetPeripheral() == ResultStatus::ok);
}


// The hooks run in order: before, then the reset, then after.
void TestHooksRunInOrder() {
	ResetCase();
	I2C_TypeDef portRegisters;
	I2CAdapterF1 i2c(&portRegisters, 36'000'000);
	EXPECT(i2c.SetParameters(Configured()) == ResultStatus::ok);
	size_t resetsSeenByBefore = 99;
	size_t resetsSeenByAfter = 99;
	i2c.beforePeripheryDeinitialization = [&resetsSeenByBefore]() -> ResultStatus {
		resetsSeenByBefore = simI2cDeInitCalls.size();
		return ResultStatus::ok;
	};
	i2c.afterPeripheryDeinitialization = [&resetsSeenByAfter]() -> ResultStatus {
		resetsSeenByAfter = simI2cDeInitCalls.size();
		return ResultStatus::ok;
	};

	EXPECT(i2c.Deinitialization() == ResultStatus::ok);
	EXPECT(resetsSeenByBefore == 0);
	EXPECT(resetsSeenByAfter == 1);
}


// A failing LL_I2C_DeInit returns error, runs no after-hook, and leaves the port initialized, so it still works.
void TestResetFailureKeepsThePortInitialized() {
	ResetCase();
	I2C_TypeDef portRegisters;
	I2CAdapterF1 i2c(&portRegisters, 36'000'000);
	EXPECT(i2c.SetParameters(Configured()) == ResultStatus::ok);
	int afterCalls = 0;
	i2c.afterPeripheryDeinitialization = [&afterCalls]() -> ResultStatus {
		afterCalls++;
		return ResultStatus::ok;
	};
	simI2cDeInitFails = true;

	EXPECT(i2c.Deinitialization() == ResultStatus::error);
	EXPECT(afterCalls == 0);
	EXPECT(i2c.ResetPeripheral() == ResultStatus::ok);
	simI2cDeInitFails = false;
}


// An initialized port is turned off by its destructor.
void TestDestructorTurnsInitializedPortOff() {
	ResetCase();
	I2C_TypeDef portRegisters;
	{
		I2CAdapterF1 i2c(&portRegisters, 36'000'000);
		EXPECT(i2c.SetParameters(Configured()) == ResultStatus::ok);
	}
	EXPECT(simI2cDeInitCalls.size() == 1 && simI2cDeInitCalls[0].instance == &portRegisters);
}


// A port that was never configured has no instance to turn off, so its destructor calls nothing.
void TestNeverInitializedDestructorDoesNothing() {
	ResetCase();
	I2C_TypeDef portRegisters;
	{
		I2CAdapterF1 i2c(&portRegisters, 36'000'000);
	}
	EXPECT(simI2cDeInitCalls.empty());
}


}


int main() {
	TestDeinitializationResetsOnlyItsOwnInstance();
	TestRunningTransferIsEndedBeforeTheReset();
	TestOperationsReturnNoInitAfterDeinitialization();
	TestSetParametersAfterDeinitializationWorks();
	TestBeforeHookFailureChangesNothing();
	TestHooksRunInOrder();
	TestResetFailureKeepsThePortInitialized();
	TestDestructorTurnsInitializedPortOff();
	TestNeverInitializedDestructorDoesNothing();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestI2cDeinitializationF1: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestI2cDeinitializationF1: all checks passed\n");
	return 0;
}
