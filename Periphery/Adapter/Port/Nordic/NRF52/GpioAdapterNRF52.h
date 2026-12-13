#pragma once
#include <Adapter/GpioAdapter.h>


using AGpio = class GpioAdapterNRF52;


// GPIO of the nRF52840 ports P0 and P1, through PIN_CNF, DIRSET and DIRCLR, OUTSET and OUTCLR, and the OUT and IN registers. A pin is
// given by its number, port * 32 + pin: P0.02 is 2 and P1.15 is 47. The base is GpioAdapter<> (no port type), as for the other ports
// without one, so a pin of this class can be the chip select of an SPI adapter (Parameters::chipSelectPin).
//
// The adapter covers output, input, the pulls, the drive strength and analog (the input buffer off). Pin interrupts (GPIOTE) and the
// peripheral functions of a pin are not in this port: a mode that needs them returns notSupported.
//
// The speed in Parameters is not used on this part. The drive strength is set by SetDrive: standard is S0S1, high is H0H1, and an
// open-drain output is always S0D1. The drive applies at the next SetParameters.
class GpioAdapterNRF52 : public GpioAdapter<> {
public:
	// The drive of an output (PIN_CNF.DRIVE): standard (S0S1) or high (H0H1).
	enum class Drive { standard, high };

	// The number of pins on P0. The pin numbers from this one up are on P1.
	static constexpr uint8 pinsPerPort = 32;


private:
	Drive drive = Drive::standard;


public:
	using GpioAdapter<>::operator=;

	GpioAdapterNRF52() = default;
	GpioAdapterNRF52(uint8 pinNumber, bool gpioInversion = false) : GpioAdapter(pinNumber, gpioInversion) { }


	void SetDrive(Drive value) {
		drive = value;
	}


	// Gives this pin back to an input with no pull and the input buffer off, the analog state. The other pins are not touched.
	virtual ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if(status != ResultStatus::ok) {
			return status;
		}

		Register()->PIN_CNF[Index()] = (GPIO_PIN_CNF_DIR_Input << GPIO_PIN_CNF_DIR_Pos) |
			(GPIO_PIN_CNF_INPUT_Disconnect << GPIO_PIN_CNF_INPUT_Pos) |
			(GPIO_PIN_CNF_PULL_Disabled << GPIO_PIN_CNF_PULL_Pos);
		Register()->DIRCLR = Mask();

		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}


protected:
	// The port register block of this pin: P0 below 32, P1 from 32 up.
	NRF_GPIO_Type* Register() const {
		return pin < pinsPerPort ? NRF_P0 : NRF_P1;
	}


	// The pin within its port, 0 to 31, and its bit in the port registers.
	uint32 Index() const {
		return pin % pinsPerPort;
	}


	uint32 Mask() const {
		return 1U << Index();
	}


	// The pull of the parameters, in PIN_CNF.PULL.
	uint32 PullField() const {
		switch(parameters.pull) {
			case Pull::Up: return GPIO_PIN_CNF_PULL_Pullup;
			case Pull::Down: return GPIO_PIN_CNF_PULL_Pulldown;
			case Pull::None: return GPIO_PIN_CNF_PULL_Disabled;
		}

		return GPIO_PIN_CNF_PULL_Disabled;
	}


	// The drive of an output, in PIN_CNF.DRIVE.
	uint32 DriveField() const {
		return drive == Drive::high ? GPIO_PIN_CNF_DRIVE_H0H1 : GPIO_PIN_CNF_DRIVE_S0S1;
	}


	virtual ResultStatus Initialization() override {
		ResultStatus status = BeforeInitialization();
		if(status != ResultStatus::ok) {
			return status;
		}

		uint32 direction = GPIO_PIN_CNF_DIR_Input;
		uint32 inputBuffer = GPIO_PIN_CNF_INPUT_Connect;
		uint32 driveField = DriveField();

		switch(parameters.mode) {
			case Mode::Input:
				break;

			case Mode::Output:
				direction = GPIO_PIN_CNF_DIR_Output;
				inputBuffer = GPIO_PIN_CNF_INPUT_Disconnect;
				break;

			case Mode::OpenDrain:
				direction = GPIO_PIN_CNF_DIR_Output;
				driveField = GPIO_PIN_CNF_DRIVE_S0D1;
				break;

			case Mode::Analog:
				inputBuffer = GPIO_PIN_CNF_INPUT_Disconnect;
				break;

			default:
				return ResultStatus::notSupported;
		}

		Register()->PIN_CNF[Index()] = (direction << GPIO_PIN_CNF_DIR_Pos) |
			(inputBuffer << GPIO_PIN_CNF_INPUT_Pos) |
			(PullField() << GPIO_PIN_CNF_PULL_Pos) |
			(driveField << GPIO_PIN_CNF_DRIVE_Pos);

		if(direction == GPIO_PIN_CNF_DIR_Output) {
			Register()->DIRSET = Mask();
		} else {
			Register()->DIRCLR = Mask();
		}

		return AfterInitialization();
	}


	virtual inline bool GetPinState() override {
		if(parameters.mode == Mode::Output) {
			return (Register()->OUT & Mask()) != 0;
		}

		return (Register()->IN & Mask()) != 0;
	}


	virtual inline void SetPinState(bool state) override {
		if(state) {
			Register()->OUTSET = Mask();
		} else {
			Register()->OUTCLR = Mask();
		}
	}


	virtual inline void TogglePinState() override {
		Register()->OUT ^= Mask();
	}
};
