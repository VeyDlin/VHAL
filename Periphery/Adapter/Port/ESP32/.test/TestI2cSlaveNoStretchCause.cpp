// This build is a chip without the stretch cause (the classic ESP32 and the ESP32-C2): the option is 0 before any header is read. The
// driver calls on_request only at the end of a read there (i2c_slave_v2.c:183-190), too late to prepare a reply, so the adapter
// does not offer slave mode, and it touches neither the driver nor the LL.
#define SOC_I2C_SLAVE_CAN_GET_STRETCH_CAUSE 0

#include <VHAL.h>
#include <driver/i2c_master.h>
#include <hal/i2c_ll.h>
#include <Adapter/Port/ESP32/Common/I2cAdapterESP.h>
#include <cstdio>

namespace {


int failureCount = 0;


void ExpectTrue(bool condition, const char *expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestI2cSlaveNoStretchCause.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define I2C_TRUE(condition) ExpectTrue((condition), #condition, __LINE__)


void TestNoStretchCauseIsNotSupported() {
	i2cHardwareStub = I2cHardwareStub();
	I2cAdapterESP adapter(I2C_NUM_0, 4, 5);

	I2cAdapterESP::Parameters parameters;
	parameters.mode = I2cAdapterESP::Mode::Slave;
	parameters.slaveAddress = 0x42;

	I2C_TRUE(adapter.SetParameters(parameters) == ResultStatus::notSupported);
	I2C_TRUE(i2cHardwareStub.calls.empty());
}


}


int main() {
	TestNoStretchCauseIsNotSupported();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestI2cSlaveNoStretchCause: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestI2cSlaveNoStretchCause: all checks passed\n");
	return 0;
}
