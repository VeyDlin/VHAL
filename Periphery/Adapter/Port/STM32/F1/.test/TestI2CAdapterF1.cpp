#include <VHAL.h>
#include <Stm32I2cSim.h>
#include <Adapter/Port/STM32/F1/I2CAdapterF1.h>
#include <cstdio>
#include <string>
#include <vector>


// Host tests of the F1 I2C adapter, which adds the ES096 workarounds to the shared I2C v1 adapter (its core is tested by the F4
// suite, on the same register model). The stuck-bus recovery is checked against a GPIO stand-in that records each level it drives.


namespace {


int failureCount = 0;

I2C_TypeDef regs;
std::vector<I2CAdapterF1::Error> errors;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestI2CAdapterF1.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestI2CAdapterF1.cpp:%d: %s is %llu, expected %llu\n", line, expression, actual, expected);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)
#define EXPECT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual, __LINE__)


// A GPIO stand-in with the calls the recovery makes. It logs each level it is driven to, as SCL0 and SDA1 and so on. With
// stuckLow set, the line reads low whatever is driven, as a slave holding SDA low does.
// The order in which the stand-ins were driven, for example "C1 D1 " for SCL high then SDA high.
std::string busLog;


// A GPIO stand-in with the calls the recovery makes. It appends each level it is driven to on busLog. With stuckLow set, the
// line reads low whatever is driven, as a slave holding SDA low does.
struct FakeGpio {
	enum class Mode { Input, OpenDrain, AlternateOpenDrain };
	enum class Pull { None, Up, Down };
	enum class Speed { Low, Medium, High, VeryHigh };

	struct Parameters {
		Mode mode = Mode::Input;
		Pull pull = Pull::None;
		Speed speed = Speed::Medium;
	};

	char name = '?';
	bool level = true;
	bool stuckLow = false;
	Parameters parameters;

	ResultStatus SetParameters(Parameters value) {
		parameters = value;
		return ResultStatus::ok;
	}

	void SetState(bool state) {
		busLog += name;
		busLog += state ? "1 " : "0 ";
		if (!stuckLow) {
			level = state;
		}
	}

	bool GetState() {
		return stuckLow ? false : level;
	}
};


// Standard mode runs at 88 kHz, the limit of ES096 2.8.5 (the repeated START setup time at 88 to 100 kHz).
void TestStandardModeRunsAt88kHz() {
	regs = I2C_TypeDef{};
	simInitClockSpeed = 0;
	I2CAdapterF1 i2c(&regs, 36000000);

	I2CAdapterF1::Parameters parameters;
	parameters.speed = I2CAdapterF1::Speed::Standard;
	EXPECT(i2c.SetParameters(parameters) == ResultStatus::ok);
	EXPECT_EQ(simInitClockSpeed, 88000);
}


// Fast mode is not limited by the errata and keeps its 400 kHz.
void TestFastModeKeepsItsClock() {
	regs = I2C_TypeDef{};
	simInitClockSpeed = 0;
	I2CAdapterF1 i2c(&regs, 36000000);

	I2CAdapterF1::Parameters parameters;
	parameters.speed = I2CAdapterF1::Speed::Fast;
	EXPECT(i2c.SetParameters(parameters) == ResultStatus::ok);
	EXPECT_EQ(simInitClockSpeed, 400000);
}


// A bus whose lines can be driven recovers: the levels are driven in the order of ES096 2.8.7 steps 2 to 11, the reset pulse is
// sent, the pins go back to alternate open drain and the peripheral is enabled.
void TestRecoverBusDrivesTheErrataSequence() {
	regs = I2C_TypeDef{};
	I2CAdapterF1 i2c(&regs, 36000000);
	simResetCount = 0;
	busLog.clear();

	FakeGpio scl;
	scl.name = 'C';
	FakeGpio sda;
	sda.name = 'D';
	LL_I2C_Enable(&regs);

	EXPECT(i2c.RecoverBus(scl, sda) == ResultStatus::ok);
	EXPECT(busLog == "C1 D1 D0 C0 C1 D1 ");
	EXPECT(scl.parameters.mode == FakeGpio::Mode::AlternateOpenDrain);
	EXPECT(sda.parameters.mode == FakeGpio::Mode::AlternateOpenDrain);
	EXPECT_EQ(simResetCount, 1);
	EXPECT((regs.CR1 & I2C_CR1_SWRST) == 0);
	EXPECT(LL_I2C_IsEnabled(&regs) != 0);
}


// A line held low by a slave cannot be driven high, so the check after SDA is raised fails. The recovery reports an error and
// leaves the peripheral disabled, with no reset pulse.
void TestRecoverBusReportsAStuckLine() {
	regs = I2C_TypeDef{};
	I2CAdapterF1 i2c(&regs, 36000000);
	simResetCount = 0;
	busLog.clear();

	FakeGpio scl;
	scl.name = 'C';
	FakeGpio sda;
	sda.name = 'D';
	sda.stuckLow = true;
	LL_I2C_Enable(&regs);

	EXPECT(i2c.RecoverBus(scl, sda) == ResultStatus::error);
	EXPECT(busLog == "C1 D1 ");
	EXPECT(LL_I2C_IsEnabled(&regs) == 0);
	EXPECT_EQ(simResetCount, 0);
}




// ES096 has no spurious bus error item, so on the F1 a bus error in a read is still reported as an error and a STOP is sent.
void TestBusErrorStaysAnErrorOnF1() {
	regs.CR1 = 0;
	regs.CR2 = 0;
	regs.SR1.suppressed = 0;
	regs.SR2.suppressed = 0;
	regs.SR1 = 0;
	regs.SR2 = 0;
	I2CAdapterF1 i2c(&regs, 36000000);
	errors.clear();
	i2c.onError = [](I2CAdapterF1::Error error) {
		errors.push_back(error);
	};
	simStopCount = 0;
	uint8 data[1] = { 0x01 };

	EXPECT(i2c.ReadByteArrayAsync(0x50, 0x10, 1, data, 1) == ResultStatus::ok);
	regs.SR1 = I2C_SR1_BERR;
	i2c.IrqErrorHandler();

	EXPECT_EQ(errors.size(), 1);
	EXPECT_EQ(simStopCount, 1);
}


// ResetPeripheral() is the shared workaround for the misplaced STOP (ES096 2.8.4); on the F1 it pulses the reset and reprograms.
void TestResetPeripheralOnF1() {
	regs = I2C_TypeDef{};
	I2CAdapterF1 i2c(&regs, 36000000);
	simResetCount = 0;

	EXPECT(i2c.ResetPeripheral() == ResultStatus::ok);
	EXPECT_EQ(simResetCount, 1);
}


int RunF1Scenarios() {
	TestStandardModeRunsAt88kHz();
	TestFastModeKeepsItsClock();
	TestRecoverBusDrivesTheErrataSequence();
	TestRecoverBusReportsAStuckLine();
	TestBusErrorStaysAnErrorOnF1();
	TestResetPeripheralOnF1();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestI2CAdapterF1: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestI2CAdapterF1: all checks passed\n");
	return 0;
}


}


int main() {
	return RunF1Scenarios();
}
