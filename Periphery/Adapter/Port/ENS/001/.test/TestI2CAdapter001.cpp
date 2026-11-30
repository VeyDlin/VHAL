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


#define I2C_EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)


void ResetRegisters() {
	simI2c0 = {};
	simSyscon = {};
}


// A master configuration initializes the block: the peripheral is enabled and the acknowledge is on.
void TestMasterConfigurationEnablesPeripheral() {
	ResetRegisters();
	I2CAdapter001 i2c(CMSDK_I2C0, 48000000);
	I2CAdapter001::Parameters parameters;

	I2C_EXPECT(i2c.SetParameters(parameters) == ResultStatus::ok);
	I2C_EXPECT(simI2c0.I2C_CR1 & (1 << 0));
	I2C_EXPECT(simI2c0.I2C_CR1 & (1 << 5));
}


}


int main() {
	TestMasterConfigurationEnablesPeripheral();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestI2CAdapter001: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestI2CAdapter001: all checks passed\n");
	return 0;
}
