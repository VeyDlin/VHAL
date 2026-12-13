#include <Bsp.h>


AUart Bsp::consoleSerial = { USART1 };
AGpio Bsp::ledPin = { GPIOC, 13 };
volatile uint32 Bsp::failedStep = 0;
ResultStatus Bsp::initStatus = ResultStatus::noInit;
volatile uint32 Bsp::consoleInputDropped = 0;
RingBuffer<uint8, Bsp::ConsoleInputSize, Memory::Inside, RingAccess::singleWriter> Bsp::consoleInput;


namespace {
	// Clock and flag waits give up after this many passes. HSE and the PLL start in well under a millisecond at 8 MHz.
	constexpr uint32 WaitPasses = 2000000;
	// The steps of Init() that can fail, as BSP::failedStep reports them.
	constexpr uint32 StepHseReady = 1;
	constexpr uint32 StepPllReady = 2;
	constexpr uint32 StepSysClockSwitch = 3;
	constexpr uint32 StepFlashLatency = 4;
	constexpr uint32 StepConsoleStart = 5;
	constexpr uint32 StepConsoleReceive = 6;
	// The console interrupt is served below the SysTick, so a received byte never delays the tick.
	constexpr uint32 ConsoleInterruptPriority = 2;


	// Calls ready() until it returns true, for at most WaitPasses passes. Returns false when the wait gives up.
	template<typename Ready>
	bool WaitFor(Ready ready) {
		for (uint32 pass = 0; pass < WaitPasses; pass++) {
			if (ready()) {
				return true;
			}
		}

		return false;
	}
}


ResultStatus Bsp::Init() {
	initStatus = InitSteps();
	return initStatus;
}


ResultStatus Bsp::GetInitStatus() {
	return initStatus;
}


ResultStatus Bsp::InitSteps() {
	failedStep = 0;

	ResultStatus status = ClockInitialization();
	if (status != ResultStatus::ok) {
		return status;
	}

	// The SysTick runs at 1 kHz from the new clock, and System::Init() reads the tick.
	SystemTickInitialization();
	System::Init();

	LedInitialization();
	PeripheralEventInitialization();

	// SetParameters() runs the beforePeripheryInitialization hook, which enables the USART clock, its pins and its interrupt.
	status = consoleSerial.SetParameters({});
	if (status != ResultStatus::ok) {
		return FailAt(StepConsoleStart);
	}

	// The receive interrupt fills consoleInput one byte at a time, so the main loop never waits for a character.
	status = consoleSerial.SetContinuousAsyncRxMode(true);
	if (status != ResultStatus::ok) {
		return FailAt(StepConsoleReceive);
	}

	return ResultStatus::ok;
}


void Bsp::ReadUniqueId(std::span<uint8, UniqueIdSize> uniqueId) {
	const volatile uint8* source = reinterpret_cast<const volatile uint8*>(UID_BASE);
	for (std::size_t index = 0; index < UniqueIdSize; index++) {
		uniqueId[index] = source[index];
	}
}


void Bsp::SetLed(bool on) {
	// The LED is wired to light at a low level, so the pin is reset to light it.
	if (on) {
		ledPin.Reset();
	} else {
		ledPin.Set();
	}
}


// The clock tree: HSE 8 MHz, PLL x9 for 72 MHz SYSCLK, APB1 at 36 MHz (the PCLK1 maximum of DS5319's clock tree) and APB2 at
// 72 MHz. The flash latency is raised before the clock is, never after: a faster clock with too few wait states reads wrong flash
// words. DS5319's flash memory access time gives two wait states above 48 MHz.
ResultStatus Bsp::ClockInitialization() {
	FLASH->ACR = FLASH_ACR_LATENCY_2 | FLASH_ACR_PRFTBE;
	if ((FLASH->ACR & FLASH_ACR_LATENCY) != FLASH_ACR_LATENCY_2) {
		return FailAt(StepFlashLatency);
	}

	LL_RCC_HSE_Enable();
	if (!WaitFor([]() -> bool { return LL_RCC_HSE_IsReady() != 0; })) {
		return FailAt(StepHseReady);
	}

	LL_RCC_PLL_ConfigDomain_SYS(LL_RCC_PLLSOURCE_HSE_DIV_1, LL_RCC_PLL_MUL_9);
	LL_RCC_PLL_Enable();
	if (!WaitFor([]() -> bool { return LL_RCC_PLL_IsReady() != 0; })) {
		return FailAt(StepPllReady);
	}

	LL_RCC_SetAHBPrescaler(LL_RCC_SYSCLK_DIV_1);
	LL_RCC_SetAPB1Prescaler(LL_RCC_APB1_DIV_2);
	LL_RCC_SetAPB2Prescaler(LL_RCC_APB2_DIV_1);
	LL_RCC_SetSysClkSource(LL_RCC_SYS_CLKSOURCE_PLL);
	if (!WaitFor([]() -> bool { return LL_RCC_GetSysClkSource() == LL_RCC_SYS_CLKSOURCE_STATUS_PLL; })) {
		return FailAt(StepSysClockSwitch);
	}

	LL_SetSystemCoreClock(72000000);
	return ResultStatus::ok;
}


void Bsp::SystemTickInitialization() {
	SysTick_Config(System::GetCoreClock() / 1000U);
}


// The LED on PC13 is a push-pull output at 2 MHz. DS5319 limits PC13 to 2 MHz in output mode, and says PC13 to PC15 must not be used
// as a current source, such as a LED driver; the LED here is lit by sinking current, which is what the pin is rated for. The pin is
// set high after its mode is written, so the LED is off from the start.
void Bsp::LedInitialization() {
	ledPin.SetParameters({ AGpio::Mode::Output, AGpio::Pull::None, AGpio::Speed::Low });
	ledPin.Set();
}


// The console pins are the USART1 defaults, with no AFIO remap: TX on PA9 and RX on PA10 (DS5319, the pin definitions table).
// TX is push-pull alternate function at 50 MHz. RX is an input with its pull-up on, so the line
// idles high while no transmitter drives it.
void Bsp::PeripheralEventInitialization() {
	consoleSerial.beforePeripheryInitialization = []() -> ResultStatus {
		LL_APB2_GRP1_EnableClock(LL_APB2_GRP1_PERIPH_USART1);

		ResultStatus status = AGpio::AlternateInit({ GPIOA, 9, 0, AGpio::Pull::None, AGpio::Speed::VeryHigh });
		if (status != ResultStatus::ok) {
			return status;
		}

		AGpio rxPin = { GPIOA, 10 };
		status = rxPin.SetParameters({ AGpio::Mode::Input, AGpio::Pull::Up, AGpio::Speed::Low });
		if (status != ResultStatus::ok) {
			return status;
		}

		NVIC_SetPriority(USART1_IRQn, ConsoleInterruptPriority);
		NVIC_EnableIRQ(USART1_IRQn);
		return ResultStatus::ok;
	};

	consoleSerial.SetOnInterrupt([](AUart::Irq irqType) {
		if (irqType != AUart::Irq::Rx) {
			return;
		}

		if (consoleInput.Push(static_cast<uint8>(consoleSerial.GetLastRxData())) != ResultStatus::ok) {
			consoleInputDropped = consoleInputDropped + 1;
		}
	});
}


ResultStatus Bsp::FailAt(uint32 step) {
	failedStep = step;
	return ResultStatus::notReady;
}
