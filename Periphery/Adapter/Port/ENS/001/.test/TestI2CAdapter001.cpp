#include <VHAL.h>
#include <Ens001Sim.h>
#include <VhalCheck.h>
#include <Adapter/Port/ENS/001/I2CAdapter001.h>


namespace {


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


}


int main() {
	TestMasterConfigurationEnablesPeripheral();
	TestSlaveModeIsRefused();

	return VhalCheck::Finish("TestI2CAdapter001");
}
