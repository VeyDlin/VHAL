#include <VHAL.h>
#include <Ens001Sim.h>
#include <cstdio>
#include <Adapter/Port/ENS/001/I2CAdapter001.h>


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestI2CAdapter001.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(long long actual, long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestI2CAdapter001.cpp:%d: %s is %lld, expected %lld\n", line, expression, actual, expected);
	}
}


#define I2C_EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)
#define I2C_EQ(actual, expected) ExpectEqual(static_cast<long long>(actual), static_cast<long long>(expected), #actual, __LINE__)


void ResetRegisters() {
	simI2c0 = {};
	simSyscon = {};
}


// Exposes the parameters the block has stored.
class I2CProbe : public I2CAdapter001 {
public:
	using I2CAdapter001::I2CAdapter001;

	Mode StoredMode() const {
		return parameters.mode;
	}
};


// A master configuration initializes the block: the peripheral is enabled and the acknowledge is on.
void TestMasterConfigurationEnablesPeripheral() {
	ResetRegisters();
	I2CAdapter001 i2c(CMSDK_I2C0, 48000000);
	I2CAdapter001::Parameters parameters;

	I2C_EXPECT(i2c.SetParameters(parameters) == ResultStatus::ok);
	I2C_EXPECT(simI2c0.I2C_CR1 & (1 << 0));
	I2C_EXPECT(simI2c0.I2C_CR1 & (1 << 5));
}


// Slave mode is refused with a status before the block is touched, and the refused mode is not stored: a stored slave mode
// would route the block's events to the slave path, which does not handle them.
void TestSlaveModeIsRefused() {
	ResetRegisters();
	I2CProbe i2c(CMSDK_I2C0, 48000000);
	I2CProbe::Parameters parameters;
	parameters.mode = I2CProbe::Mode::Slave;

	I2C_EXPECT(i2c.SetParameters(parameters) == ResultStatus::notSupported);
	I2C_EXPECT(i2c.StoredMode() == I2CProbe::Mode::Master);
	I2C_EQ(simSyscon.APB_CLKEN, 0);
	I2C_EQ(simI2c0.I2C_CR1, 0);
}


}


int main() {
	TestMasterConfigurationEnablesPeripheral();
	TestSlaveModeIsRefused();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestI2CAdapter001: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestI2CAdapter001: all checks passed\n");
	return 0;
}
