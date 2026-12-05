#pragma once
#include <Adapter/Port/STM32/Common/I2CAdapterI2c.h>


using AI2C = class I2CAdapterF1;


// I2C master on the STM32F1 peripheral (I2C v1, RM0008 section 26). The shared adapter does the transfers. The F1 errata of
// ES096 that touch this adapter are handled here:
//   - 2.8.5: standard mode runs at 88 kHz, not 100 kHz, because the repeated START setup time can be violated at 88 to 100 kHz.
//   - 2.8.7: a stuck analog filter can hold BUSY set after reset. RecoverBus() drives SCL and SDA by hand to release it.
// The F4 errata are not the same, so the F4 adapter keeps the speed as it is set.
class I2CAdapterF1 : public I2CAdapterI2c {
public:
	// Pulses the software reset of the peripheral (CR1 SWRST). The application calls it after a wait that ran out, as the
	// ES096 2.8.4 workaround asks, when a misplaced STOP has left the peripheral unable to send a START. It refuses while a
	// transfer is running.
	ResultStatus ResetPeripheral() {
		if (state == ResultStatus::busy) {
			return ResultStatus::busy;
		}

		LL_I2C_EnableReset(i2cHandle);
		LL_I2C_DisableReset(i2cHandle);
		return ResultStatus::ok;
	}



	// Releases a bus whose analog filter holds a line low (ES096 2.8.7). The SCL and SDA pins are driven by hand, open drain, in the
	// order of the errata: SDA is high and then low, and SCL is low, high, and SDA is high again. Each level is read back and a
	// line that does not follow is reported as error; the peripheral then stays disabled and the pins stay as outputs. On success
	// the software reset is pulsed, the pins go back to alternate open drain, and the peripheral is enabled.
	// The GpioAdapter type is the GPIO adapter of the SCL and SDA pins: it needs Parameters with mode, pull and speed, Mode with
	// OpenDrain and AlternateOpenDrain, Pull::None and Speed::Medium, SetParameters(), SetState() and GetState().
	template<typename GpioAdapter>
	ResultStatus RecoverBus(GpioAdapter &scl, GpioAdapter &sda) {
		if (state == ResultStatus::busy) {
			return ResultStatus::busy;
		}

		LL_I2C_Disable(i2cHandle);

		typename GpioAdapter::Parameters output;
		output.mode = GpioAdapter::Mode::OpenDrain;
		output.pull = GpioAdapter::Pull::None;
		output.speed = GpioAdapter::Speed::Medium;
		scl.SetParameters(output);
		sda.SetParameters(output);

		scl.SetState(true);
		sda.SetState(true);
		if (!LevelFollows(scl, true) || !LevelFollows(sda, true)) {
			return ResultStatus::error;
		}

		sda.SetState(false);
		if (!LevelFollows(sda, false)) {
			return ResultStatus::error;
		}

		scl.SetState(false);
		if (!LevelFollows(scl, false)) {
			return ResultStatus::error;
		}

		scl.SetState(true);
		if (!LevelFollows(scl, true)) {
			return ResultStatus::error;
		}

		sda.SetState(true);
		if (!LevelFollows(sda, true)) {
			return ResultStatus::error;
		}

		LL_I2C_EnableReset(i2cHandle);
		LL_I2C_DisableReset(i2cHandle);

		typename GpioAdapter::Parameters alternate;
		alternate.mode = GpioAdapter::Mode::AlternateOpenDrain;
		alternate.pull = GpioAdapter::Pull::None;
		alternate.speed = GpioAdapter::Speed::Medium;
		scl.SetParameters(alternate);
		sda.SetParameters(alternate);

		LL_I2C_Enable(i2cHandle);
		return ResultStatus::ok;
	}



	I2CAdapterF1() = default;
	I2CAdapterF1(I2C_TypeDef *i2c, uint32 busClockHz):I2CAdapterI2c(i2c, busClockHz) { }



protected:
	// The number of reads of a line that is polled after it is driven. The analog filter follows the pin after a transition, so the
	// level is read again for a while before the line is called stuck.
	static constexpr uint32 levelPollLimit = 1000;



	virtual uint32 ClockSpeedHz() const override {
		if (parameters.speed == Speed::Standard) {
			return 88000;
		}

		return I2CAdapterI2c::ClockSpeedHz();
	}



private:
	template<typename GpioAdapter>
	static bool LevelFollows(GpioAdapter &gpio, bool level) {
		for (uint32 read = 0; read < levelPollLimit; read++) {
			if (gpio.GetState() == level) {
				return true;
			}
		}

		return false;
	}
};
