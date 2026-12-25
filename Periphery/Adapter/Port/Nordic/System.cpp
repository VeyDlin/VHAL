#include <VHAL.h>
#include <System/NestedCriticalSection.h>
#include <Utilities/Time/Ticks.h>
#include <cstdint>
#if defined(VHAL_RTOS_FREERTOS)
	#include <OS/Rtos.h>
#endif


#if defined(VHAL_NORDIC)


// The first word of the application's vector table, placed by the linker script at the start of the application region. The MBR and the
// SoftDevice sit below it, so VTOR must point here before any interrupt is enabled.
extern "C" const uint32 __isr_vector[];


namespace {


// The number of polls for HFXO before the port gives up. A crystal that does not start stops the board here, rather than running on the
// 16 MHz RC oscillator at a clock the rest of the port does not expect.
constexpr uint32 hfxoStartPolls = 1000000U;


// Starts the 64 MHz crystal oscillator (TASKS_HFCLKSTART) and waits for EVENTS_HFCLKSTARTED. SystemCoreClock is 64 MHz from the MDK.
void StartHighFrequencyCrystal() {
	NRF_CLOCK->EVENTS_HFCLKSTARTED = 0;
	NRF_CLOCK->TASKS_HFCLKSTART = CLOCK_TASKS_HFCLKSTART_TASKS_HFCLKSTART_Trigger;

	for (uint32 poll = 0; poll < hfxoStartPolls; poll++) {
		if (NRF_CLOCK->EVENTS_HFCLKSTARTED != 0) {
			return;
		}
	}

	System::Abort("HFXO did not start", __FILE__, __LINE__);
}


// The PRIMASK operations of the nesting critical section, with the CMSIS intrinsics.
struct NrfInterrupts {
	static uint32 ReadMask() {
		return __get_PRIMASK();
	}


	static void Disable() {
		__disable_irq();
	}


	static void Enable() {
		__enable_irq();
	}
};


}


// The 1 ms tick: SysTick runs from SystemCoreClock, and its handler is the tick of System. With FreeRTOS the kernel's tick is in the same
// handler, after the VHAL tick, so both clocks count the same milliseconds. Without FreeRTOS the handler is the VHAL tick alone.
extern "C" void SysTick_Handler(void) {
	System::TickHandler();
#if defined(VHAL_RTOS_FREERTOS)
	OS::Rtos::HandleSysTickInterrupt();
#endif
}


void System::InitPlatform() {
	SCB->VTOR = static_cast<uint32>(reinterpret_cast<std::uintptr_t>(__isr_vector));

	StartHighFrequencyCrystal();

	// One tick per millisecond: SystemCoreClock cycles in a second, so SystemCoreClock / 1000 cycles in a millisecond.
	if (SysTick_Config(SystemCoreClock / 1000U) != 0U) {
		System::Abort("SysTick reload out of range", __FILE__, __LINE__);
	}
}


void System::Reset() {
	NVIC_SystemReset();
}


// The nesting logic is shared with the other ports (System/NestedCriticalSection.h). This file only supplies the PRIMASK operations.
void System::CriticalSection(bool isEnable) {
	if (isEnable) {
		NestedCriticalSection<NrfInterrupts>::Enter();
	} else {
		NestedCriticalSection<NrfInterrupts>::Leave();
	}
}


uint32 System::GetCoreTick() {
	return DWT->CYCCNT;
}


// The Cortex-M4 cycle counter (DWT) is the microsecond clock. It is started here and reads zero after the reset of the counter.
bool System::InitDelayUs() {
	CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
	DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
	DWT->CYCCNT = 0;

	__asm volatile("NOP");
	__asm volatile("NOP");
	__asm volatile("NOP");

	return static_cast<bool>(DWT->CYCCNT);
}


void System::DelayUs(uint32 delay) {
	uint32 maxDelayTicks = 1 + (delay / Ticks::usPerMs) + 1;
	uint32 startSysTick = GetTick32();
	uint32 startCoreTick = GetCoreTick();
	uint32 targetDelta = delay * (GetCoreClock() / 1000000);

	while (!Ticks::Elapsed(GetCoreTick(), startCoreTick, targetDelta)) {
		if (Ticks::Exceeded(GetTick32(), startSysTick, maxDelayTicks)) {
			break;
		}
	}
}


// The FICR device identifier: two words, and the third word is zero.
System::DeviceId System::GetDeviceId() {
	return DeviceId {
		.words = {
			NRF_FICR->DEVICEID[0],
			NRF_FICR->DEVICEID[1],
			0
		}
	};
}


bool System::IsInterrupt() {
	return __get_IPSR() != 0;
}


#endif
