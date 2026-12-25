#include <Bsp.h>


volatile uint32 Bsp::failedStep = 0;
AUsb Bsp::usbAdapter;
ResultStatus Bsp::initStatus = ResultStatus::noInit;


namespace {
	// Clock and flag waits give up after this many passes. HSE and the PLL start in well under a millisecond at 16 MHz.
	constexpr uint32 WaitPasses = 2000000;
	// The steps of Init() that can fail, as BSP::failedStep reports them.
	constexpr uint32 StepHseReady = 1;
	constexpr uint32 StepPllReady = 2;
	constexpr uint32 StepSysClockSwitch = 3;
	constexpr uint32 StepFlashLatency = 4;
	// The LED on PC13 and the key on PA0.
	constexpr uint32 LedPin = LL_GPIO_PIN_13;
	constexpr uint32 KeyPin = LL_GPIO_PIN_0;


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
	failedStep = 0;

	initStatus = InitClock();
	if (initStatus != ResultStatus::ok) {
		return initStatus;
	}

	// The SysTick runs at 1 kHz from the new clock, and System::Init() reads the tick.
	InitSystemTick();
	System::Init();

	InitPeripheralClocks();
	InitPins();
	InitInterrupts();

	return initStatus;
}


ResultStatus Bsp::GetInitStatus() {
	return initStatus;
}


void Bsp::ReadUniqueId(std::span<uint8, UniqueIdSize> uniqueId) {
	const volatile uint8* source = reinterpret_cast<const volatile uint8*>(UID_BASE);
	for (std::size_t index = 0; index < UniqueIdSize; index++) {
		uniqueId[index] = source[index];
	}
}


void Bsp::SetLed(bool on) {
	// The LED is wired to light at a low level.
	if (on) {
		LL_GPIO_ResetOutputPin(GPIOC, LedPin);
	} else {
		LL_GPIO_SetOutputPin(GPIOC, LedPin);
	}
}


bool Bsp::IsKeyPressed() {
	return LL_GPIO_IsInputPinSet(GPIOA, KeyPin) == 0;
}


// The clock tree: HSE 25 MHz, PLL M 25, N 192, P 2 (96 MHz SYSCLK) and Q 4 (48 MHz for USB). APB1 runs at 48 MHz and APB2 at 96 MHz.
// The flash latency is raised before the clock is, never after: a faster clock with too few wait states reads wrong flash words.
ResultStatus Bsp::InitClock() {
	// Three wait states at 90 MHz to 100 MHz (RM0383 Table 5), with the prefetch and both caches.
	FLASH->ACR = FLASH_ACR_LATENCY_3WS | FLASH_ACR_PRFTEN | FLASH_ACR_ICEN | FLASH_ACR_DCEN;
	if ((FLASH->ACR & FLASH_ACR_LATENCY) != FLASH_ACR_LATENCY_3WS) {
		return FailAt(StepFlashLatency);
	}

	LL_RCC_HSE_Enable();
	if (!WaitFor([]() -> bool { return LL_RCC_HSE_IsReady() != 0; })) {
		return FailAt(StepHseReady);
	}

	LL_RCC_PLL_ConfigDomain_SYS(LL_RCC_PLLSOURCE_HSE, LL_RCC_PLLM_DIV_25, 192, LL_RCC_PLLP_DIV_2);
	LL_RCC_PLL_ConfigDomain_48M(LL_RCC_PLLSOURCE_HSE, LL_RCC_PLLM_DIV_25, 192, LL_RCC_PLLQ_DIV_4);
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

	LL_SetSystemCoreClock(96000000);
	return ResultStatus::ok;
}


void Bsp::InitPeripheralClocks() {
	LL_AHB1_GRP1_EnableClock(LL_AHB1_GRP1_PERIPH_GPIOA | LL_AHB1_GRP1_PERIPH_GPIOC | LL_AHB1_GRP1_PERIPH_DMA2);
	LL_AHB2_GRP1_EnableClock(LL_AHB2_GRP1_PERIPH_OTGFS);
}


// USB D- on PA11 and D+ on PA12 are alternate function 10 (OTG_FS) at very high speed with no pull. The transceiver drives them.
void Bsp::InitPins() {
	LL_GPIO_SetPinMode(GPIOA, LL_GPIO_PIN_11, LL_GPIO_MODE_ALTERNATE);
	LL_GPIO_SetAFPin_8_15(GPIOA, LL_GPIO_PIN_11, LL_GPIO_AF_10);
	LL_GPIO_SetPinSpeed(GPIOA, LL_GPIO_PIN_11, LL_GPIO_SPEED_FREQ_VERY_HIGH);
	LL_GPIO_SetPinPull(GPIOA, LL_GPIO_PIN_11, LL_GPIO_PULL_NO);

	LL_GPIO_SetPinMode(GPIOA, LL_GPIO_PIN_12, LL_GPIO_MODE_ALTERNATE);
	LL_GPIO_SetAFPin_8_15(GPIOA, LL_GPIO_PIN_12, LL_GPIO_AF_10);
	LL_GPIO_SetPinSpeed(GPIOA, LL_GPIO_PIN_12, LL_GPIO_SPEED_FREQ_VERY_HIGH);
	LL_GPIO_SetPinPull(GPIOA, LL_GPIO_PIN_12, LL_GPIO_PULL_NO);

	// The key is read with the pull-up on: it pulls the pin to ground when pressed.
	LL_GPIO_SetPinMode(GPIOA, KeyPin, LL_GPIO_MODE_INPUT);
	LL_GPIO_SetPinPull(GPIOA, KeyPin, LL_GPIO_PULL_UP);

	// The LED starts off.
	LL_GPIO_SetOutputPin(GPIOC, LedPin);
	LL_GPIO_SetPinMode(GPIOC, LedPin, LL_GPIO_MODE_OUTPUT);
	LL_GPIO_SetPinOutputType(GPIOC, LedPin, LL_GPIO_OUTPUT_PUSHPULL);
	LL_GPIO_SetPinSpeed(GPIOC, LedPin, LL_GPIO_SPEED_FREQ_LOW);
}


// The USB interrupt is served at priority 1 and SysTick at priority 3, so the USB event handling is not delayed by the tick. With FreeRTOS
// the USB interrupt is at 6, which may call xTaskNotifyFromISR: the kernel allows a FromISR call from a level of 5 or below in urgency, and
// configMAX_SYSCALL_INTERRUPT_PRIORITY is 5 (Application/DemoUsbNetwork/Config/FreeRTOSConfig.h). The path from this interrupt to the call,
// with the lines that show it (paths from the VHAL root, or from .demo/STM32F4):
//   .demo/STM32F4/Bsp/Irq/DeviceIrq.cpp:7                     OTG_FS_IRQHandler calls Bsp::usbAdapter.IrqHandler()
//   Periphery/Adapter/Port/STM32/Common/UsbDwc2.h:1462,1496   the end of an OUT or an IN transfer calls CallTransferComplete
//   Periphery/Adapter/Port/STM32/Common/UsbDwc2.h:428-430     CallTransferComplete calls onTransferComplete
//   Common/Protocols/Usb/Device/UsbDevice.h:448               the device calls the owner's OnTransferComplete
//   Common/Protocols/Usb/Class/Cdc/NcmFunction.h:642,651      OnTransferComplete calls RequestService
//   Common/Protocols/Usb/Class/Cdc/NcmFunction.h:1200-1202    RequestService calls the service handler
//   Common/Protocols/Network/TcpIp/RtosRunner.h:183,222-223   the handler is Kick, which signals the worker
//   Periphery/OS/Port/FreeRTOS/Wrapper.h:160-163              wSignal in an interrupt calls xTaskNotifyFromISR
// The kernel checks the level in xTaskGenericNotifyFromISR (Periphery/OS/Port/FreeRTOS/Kernel/tasks.c:5071). The port sets PendSV and SysTick
// to its lowest level when the scheduler starts (Periphery/OS/Port/FreeRTOS/Kernel/portable/GCC/ARM_CM4F/port.c:390-391).
void Bsp::InitInterrupts() {
	NVIC_SetPriority(SysTick_IRQn, 3);
#ifdef VHAL_RTOS
	NVIC_SetPriority(OTG_FS_IRQn, 6);
#else
	NVIC_SetPriority(OTG_FS_IRQn, 1);
#endif
	NVIC_EnableIRQ(OTG_FS_IRQn);
}


void Bsp::InitSystemTick() {
	// The reload value is one period of 1 ms. SysTick_Config() fails only for a reload value above the counter's range, which a
	// 96 MHz clock cannot reach.
	SysTick_Config(System::GetCoreClock() / 1000U);
}


ResultStatus Bsp::FailAt(uint32 step) {
	failedStep = step;
	return ResultStatus::notReady;
}
