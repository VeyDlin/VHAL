#pragma once
#include <Adapter/GPIOAdapter.h>



using AGPIO = class GPIOAdapterF1;


// The GPIO of the STM32F1 family. A pin's mode and speed are two bit fields of CRL or CRH, which the LL driver writes, and
// the F1 has no alternate-function number per pin: a peripheral's pins are moved by the AFIO remap, which the peripheral's
// adapter sets. So an alternate parameter other than zero is refused, and the EXTI line of a pin is routed through AFIO_EXTICR.
class GPIOAdapterF1 : public GPIOAdapter<GPIO_TypeDef> {
public:
	using GPIOAdapter<GPIO_TypeDef>::operator=;

	GPIOAdapterF1() { }
	GPIOAdapterF1(GPIO_TypeDef *gpioPort, uint8 gpioPin, bool gpioInversion = false):GPIOAdapter(gpioPort, gpioPin, gpioInversion) { }
	GPIOAdapterF1(IO &io):GPIOAdapter(io) { }


	// Serves only the EXTI line of this pin. A line that the pin owns and that is unmasked (EXTI_IMR) raises the vector, so
	// its pending bit is cleared here whatever the mode is; otherwise the vector would re-enter for ever. The callback
	// runs only in an interrupt mode. A masked line or a line of another port keeps its pending bit, and the shared vector
	// leaves it alone. ConfigureExti() clears the bit before it unmasks the line, so an edge from before that is never
	// served.
	virtual inline void IrqHandler() override {
		// IsExtiOwned() reads AFIO, which is clocked only once a line is in use, so it comes after the EXTI checks.
		if(!LL_EXTI_IsActiveFlag_0_31(pin) || LL_EXTI_IsEnabledIT_0_31(pin) == 0 || !IsExtiOwned()) {
			return;
		}

		LL_EXTI_ClearFlag_0_31(pin);

		if(!IsInterruptMode(parameters.mode)) {
			return;
		}

		GPIOAdapter<GPIO_TypeDef>::IrqHandler();
	}



	// Gives this pin back to analog mode, the reset state of its CNF and MODE bits. LL_GPIO_DeInit is not called, because it
	// resets the whole port and would change the other pins. The EXTI line of this pin is switched off only when the EXTI port
	// selection points at this port. The pull is not written: an analog pin has no pull, and the ODR bit of the pin keeps its
	// value. The clock and the NVIC lines are left to the BSP's afterPeripheryDeinitialization. There is no destructor:
	// AlternateInit() and AnalogInit() build a temporary adapter that must keep its pin.
	virtual ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if(status != ResultStatus::ok) {
			return status;
		}

		ReleaseExti();
		LL_GPIO_SetPinMode(port, pin, LL_GPIO_MODE_ANALOG);

		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}



	static inline ResultStatus AlternateInit(AlternateParameters val) {
		return GPIOAdapter<GPIO_TypeDef>::AlternateInitBase<AGPIO>(val);
	}

	static inline ResultStatus AlternateOpenDrainInit(AlternateParameters val)  {
		return GPIOAdapter<GPIO_TypeDef>::AlternateOpenDrainInitBase<AGPIO>(val);
	}

	static inline ResultStatus AnalogInit(AnalogParameters val)  {
		return GPIOAdapter<GPIO_TypeDef>::AnalogInitBase<AGPIO>(val);
	}


protected:
	virtual inline bool GetPinState() override {
		if(parameters.mode == Mode::Output) {
			return static_cast<bool>(LL_GPIO_IsOutputPinSet(port, pin));
		}
		return static_cast<bool>(LL_GPIO_IsInputPinSet(port, pin));
	}





	virtual inline void SetPinState(bool state) override {
		if(state) {
			LL_GPIO_SetOutputPin(port, pin);
		} else {
			LL_GPIO_ResetOutputPin(port, pin);
		}
	}





	virtual inline void TogglePinState() override {
		LL_GPIO_TogglePin(port, pin);
	}





	virtual ResultStatus Initialization() override {
		// The F1 has no alternate-function number: a peripheral's pins are moved by its AFIO remap, not by this parameter.
		if(IsAlternate() && alternate != 0) {
			return ResultStatus::invalidParameter;
		}

		OnEnableClock();

		ResultStatus status = BeforeInitialization();
		if(status != ResultStatus::ok) {
			return status;
		}



		if(IsNormal() || IsAlternate() || IsAnalog()) {
			ReleaseExti();

			LL_GPIO_InitTypeDef init = {
				.Pin = pin,
				.Mode = CastMode(),
				.Speed = CastSpeed(),
				.OutputType = CastOutputType(),
				.Pull = CastPull()
			};
			SystemAssert(LL_GPIO_Init(port, &init) == ErrorStatus::SUCCESS);

			return AfterInitialization();
		}


		if(IsInterrupt()) {
			SystemAssert(interruptPeripheryInitialization != nullptr);

			if(!IsExtiLineAvailable()) {
				return ResultStatus::notAvailable;
			}

			ConfigureInputPin();

			ConfigureExti();

			InterruptInitialization();

			return AfterInitialization();
		}


		if(IsEvent()) {
			SystemAssert(eventPeripheryInitialization != nullptr);

			if(!IsExtiLineAvailable()) {
				return ResultStatus::notAvailable;
			}

			ConfigureInputPin();

			ConfigureExti();

			EventInitialization();

			return AfterInitialization();
		}


		return ResultStatus::invalidParameter;
	}





	// The GPIO ports of the F1 hang on APB2, not on AHB1 as on the F4.
	virtual void OnEnableClock() {
#ifdef GPIOA
			if(port == GPIOA) {
				LL_APB2_GRP1_EnableClock(LL_APB2_GRP1_PERIPH_GPIOA);
				return;
			}
#endif

#ifdef GPIOB
			if(port == GPIOB) {
				LL_APB2_GRP1_EnableClock(LL_APB2_GRP1_PERIPH_GPIOB);
				return;
			}
#endif

#ifdef GPIOC
			if(port == GPIOC) {
				LL_APB2_GRP1_EnableClock(LL_APB2_GRP1_PERIPH_GPIOC);
				return;
			}
#endif

#ifdef GPIOD
			if(port == GPIOD) {
				LL_APB2_GRP1_EnableClock(LL_APB2_GRP1_PERIPH_GPIOD);
				return;
			}
#endif

#ifdef GPIOE
			if(port == GPIOE) {
				LL_APB2_GRP1_EnableClock(LL_APB2_GRP1_PERIPH_GPIOE);
				return;
			}
#endif

#ifdef GPIOF
			if(port == GPIOF) {
				LL_APB2_GRP1_EnableClock(LL_APB2_GRP1_PERIPH_GPIOF);
				return;
			}
#endif

#ifdef GPIOG
			if(port == GPIOG) {
				LL_APB2_GRP1_EnableClock(LL_APB2_GRP1_PERIPH_GPIOG);
				return;
			}
#endif
	}





private:
	static inline constexpr uint32 ExtiLines[16] = {
		LL_GPIO_AF_EXTI_LINE0, LL_GPIO_AF_EXTI_LINE1, LL_GPIO_AF_EXTI_LINE2, LL_GPIO_AF_EXTI_LINE3,
		LL_GPIO_AF_EXTI_LINE4, LL_GPIO_AF_EXTI_LINE5, LL_GPIO_AF_EXTI_LINE6, LL_GPIO_AF_EXTI_LINE7,
		LL_GPIO_AF_EXTI_LINE8, LL_GPIO_AF_EXTI_LINE9, LL_GPIO_AF_EXTI_LINE10, LL_GPIO_AF_EXTI_LINE11,
		LL_GPIO_AF_EXTI_LINE12, LL_GPIO_AF_EXTI_LINE13, LL_GPIO_AF_EXTI_LINE14, LL_GPIO_AF_EXTI_LINE15
	};



	// The line is in use when an interrupt, event or edge enable of it is set. Its owner is read from AFIO, which
	// ConfigureExti() has clocked, so IsExtiOwned() is called only for a line in use.
	bool IsExtiLineInUse() {
		return LL_EXTI_IsEnabledIT_0_31(pin) != 0 || LL_EXTI_IsEnabledEvent_0_31(pin) != 0
			|| LL_EXTI_IsEnabledRisingTrig_0_31(pin) != 0 || LL_EXTI_IsEnabledFallingTrig_0_31(pin) != 0;
	}



	bool IsExtiOwned() {
		return LL_GPIO_AF_GetEXTISource(ExtiLines[PinIndex(pin)]) == CastExtiPort();
	}



	bool IsExtiLineAvailable() {
		bool lineInUse = IsExtiLineInUse();
		return CanTakeExtiLine(lineInUse, lineInUse && IsExtiOwned());
	}



	// Switches the EXTI line of this pin off when the pin owns it. Called when the pin leaves the interrupt and event
	// modes, so that its edges no longer raise the line.
	void ReleaseExti() {
		bool lineInUse = IsExtiLineInUse();
		if(!ShouldReleaseExtiLine(lineInUse, lineInUse && IsExtiOwned())) {
			return;
		}

		LL_EXTI_DisableIT_0_31(pin);
		LL_EXTI_DisableEvent_0_31(pin);
		LL_EXTI_DisableRisingTrig_0_31(pin);
		LL_EXTI_DisableFallingTrig_0_31(pin);
		LL_EXTI_ClearFlag_0_31(pin);
	}



	// Sets the pin as an input. The F1 reads an input with no pull as floating (CNF 01), and an input with a pull as CNF 10
	// with the pull in ODR (RM0008, section 9.1, Table 20). The pull is written only for an input that has one.
	void ConfigureInputPin() {
		if(parameters.pull != Pull::None) {
			LL_GPIO_SetPinPull(port, pin, CastPull());
		}

		LL_GPIO_SetPinMode(port, pin, CastInputMode());
	}



	// Selects the port and the edges of the EXTI line, and sets the interrupt or the event mask. The AFIO clock is enabled
	// here, because the port selection lives in AFIO_EXTICR.
	void ConfigureExti() {
		LL_APB2_GRP1_EnableClock(LL_APB2_GRP1_PERIPH_AFIO);
		LL_GPIO_AF_SetEXTISource(CastExtiPort(), ExtiLines[PinIndex(pin)]);

		LL_EXTI_DisableIT_0_31(pin);
		LL_EXTI_DisableEvent_0_31(pin);
		LL_EXTI_ClearFlag_0_31(pin);

		if(HasRisingEdge(parameters.mode)) {
			LL_EXTI_EnableRisingTrig_0_31(pin);
		} else {
			LL_EXTI_DisableRisingTrig_0_31(pin);
		}

		if(HasFallingEdge(parameters.mode)) {
			LL_EXTI_EnableFallingTrig_0_31(pin);
		} else {
			LL_EXTI_DisableFallingTrig_0_31(pin);
		}

		if(IsInterruptMode(parameters.mode)) {
			LL_EXTI_EnableIT_0_31(pin);
		} else {
			LL_EXTI_EnableEvent_0_31(pin);
		}
	}



	uint32 CastExtiPort() const {
#ifdef GPIOA
		if(port == GPIOA) {
			return LL_GPIO_AF_EXTI_PORTA;
		}
#endif

#ifdef GPIOB
		if(port == GPIOB) {
			return LL_GPIO_AF_EXTI_PORTB;
		}
#endif

#ifdef GPIOC
		if(port == GPIOC) {
			return LL_GPIO_AF_EXTI_PORTC;
		}
#endif

#ifdef GPIOD
		if(port == GPIOD) {
			return LL_GPIO_AF_EXTI_PORTD;
		}
#endif

#ifdef GPIOE
		if(port == GPIOE) {
			return LL_GPIO_AF_EXTI_PORTE;
		}
#endif

#ifdef GPIOF
		if(port == GPIOF) {
			return LL_GPIO_AF_EXTI_PORTF;
		}
#endif

#ifdef GPIOG
		if(port == GPIOG) {
			return LL_GPIO_AF_EXTI_PORTG;
		}
#endif

		SystemAbort();
		return 0;
	}



	constexpr uint32 CastMode() const {
		switch (parameters.mode) {
			case Mode::Output:
			case Mode::OpenDrain:
				return LL_GPIO_MODE_OUTPUT;
			break;

			case Mode::Alternate:
			case Mode::AlternateOpenDrain:
				return LL_GPIO_MODE_ALTERNATE;
			break;

			case Mode::Analog:
				return LL_GPIO_MODE_ANALOG;
			break;

			case Mode::Input:
			default:
				return CastInputMode();
			break;
		}
	}



	constexpr uint32 CastInputMode() const {
		return parameters.pull == Pull::None ? LL_GPIO_MODE_FLOATING : LL_GPIO_MODE_INPUT;
	}



	// The F1 has three output speeds, 2, 10 and 50 MHz. VeryHigh is the 50 MHz of the High speed.
	constexpr uint32 CastSpeed() const {
		switch (parameters.speed) {
			case Speed::Low:
				return LL_GPIO_SPEED_FREQ_LOW;
			break;

			case Speed::Medium:
				return LL_GPIO_SPEED_FREQ_MEDIUM;
			break;

			case Speed::High:
			case Speed::VeryHigh:
				return LL_GPIO_SPEED_FREQ_HIGH;
			break;

			default:
				return LL_GPIO_SPEED_FREQ_MEDIUM;
			break;
		}
	}



	constexpr uint32 CastPull() const {
		switch (parameters.pull) {
			// The floating input takes no pull, and LL_GPIO_Init reads this field only for an input with a pull. The F1 LL has
			// no no-pull value, so the field is zero here.
			case Pull::None:
				return LL_GPIO_PULL_DOWN;
			break;

			case Pull::Up:
				return LL_GPIO_PULL_UP;
			break;

			case Pull::Down:
				return LL_GPIO_PULL_DOWN;
			break;

			default:
				return LL_GPIO_PULL_DOWN;
			break;
		}
	}



	constexpr uint32 CastOutputType() const {
		switch (parameters.mode) {
			case Mode::OpenDrain:
			case Mode::AlternateOpenDrain:
				return LL_GPIO_OUTPUT_OPENDRAIN;
			break;

			case Mode::Output:
			default:
				return LL_GPIO_OUTPUT_PUSHPULL;
			break;
		}
	}



	inline bool IsNormal() {
		switch (parameters.mode) {
			case Mode::Input:
			case Mode::Output:
			case Mode::OpenDrain:
				return true;
			break;

			default:
				return false;
			break;
		}
	}


	inline bool IsInterrupt() {
		switch (parameters.mode) {
			case Mode::InterruptRising:
			case Mode::InterruptFalling:
			case Mode::InterruptRisingFalling:
				return true;
			break;

			default:
				return false;
			break;
		}
	}



	inline bool IsEvent() {
		switch (parameters.mode) {
			case Mode::EventRising:
			case Mode::EventFalling:
			case Mode::EventRisingFalling:
				return true;
			break;

			default:
				return false;
			break;
		}
	}



	inline bool IsAlternate() {
		switch (parameters.mode) {
			case Mode::Alternate:
			case Mode::AlternateOpenDrain:
				return true;
			break;

			default:
				return false;
			break;
		}
	}



	inline bool IsAnalog() {
		return parameters.mode == Mode::Analog;
	}
};
