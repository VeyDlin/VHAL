#include <VHAL.h>

#if defined(VHAL_ZEPHYR)

// The critical section below masks one core's interrupts. With SMP, irq_lock takes a global lock that another core can hold, so a
// section would not stop that core.
#if defined(CONFIG_SMP)
	#error "VHAL: the Zephyr port's critical section is single-core. Build the application without CONFIG_SMP"
#endif


namespace {


// Nesting state of System::CriticalSection. Only the outermost enter keeps its irq_lock key; inner sections count, and the outermost
// leave passes the kept key to irq_unlock. Zephyr's keys are opaque, so they are stored and never compared.
volatile uint32 criticalDepth = 0;
volatile unsigned int criticalKey = 0;

// DelayMs before the kernel or in an interrupt busy-waits. The busy wait is split into chunks of this many milliseconds, so that the
// microseconds passed to k_busy_wait stay in 32 bits.
constexpr uint32 maxBusyWaitChunkMs = 1000U;


// The 1 ms tick that System::GetTick32 reads. The port has no SysTick handler, so this periodic timer keeps the low word of the tick
// in step with k_uptime_get(). Zephyr runs timer expiry functions in interrupt context (k_timer, kernel.h).
void TickExpiry([[maybe_unused]] struct k_timer* timer) {
	System::tickLow = k_uptime_get_32();
}


K_TIMER_DEFINE(tickTimer, TickExpiry, nullptr);


}


void System::InitPlatform() {
#ifdef VHAL_SYSTEM_CONSOLE
	// printk sends the text to the console that Zephyr configures (CONFIG_PRINTK, the console driver of the board). Input is not read on
	// this port, so the read handler reports that no byte is waiting.
	SetWriteHandler([](const char* string, size_t size) {
		printk("%.*s", static_cast<int>(size), string);
	});

	SetReadHandler([]() -> int {
		return -1;
	});
#endif

	// In a thread, the wait sleeps so that the other threads run. In an interrupt, or before the kernel starts, nothing can sleep: the wait
	// busy-waits and returns true, so DelayMs does not run its own loop.
	rtosDelayMsHandle = [](uint32 delay) -> bool {
		if (k_is_in_isr() || k_is_pre_kernel()) {
			uint32 remaining = delay;
			while (remaining > 0U) {
				uint32 chunk = (remaining < maxBusyWaitChunkMs) ? remaining : maxBusyWaitChunkMs;
				k_busy_wait(chunk * 1000U);
				remaining = remaining - chunk;
			}
			return true;
		}

		k_msleep(static_cast<int32>(delay));
		return true;
	};

	// Starts the tick for GetTick32. The timer needs the kernel, so System::Init must run after the kernel has started.
	k_timer_start(&tickTimer, K_MSEC(1), K_MSEC(1));
}


uint64 System::GetTick() {
	return static_cast<uint64>(k_uptime_get());
}


uint64 System::GetMs() {
	// Zephyr counts the tick in milliseconds here (k_uptime_get), so the tick and the millisecond are the same unit.
	return static_cast<uint64>(k_uptime_get());
}


uint32 System::GetCoreTick() {
	return k_cycle_get_32();
}


uint32 System::GetCoreClock() {
	return sys_clock_hw_cycles_per_sec();
}


bool System::InitDelayUs() {
	return true;
}


void System::DelayUs(uint32 delay) {
	k_busy_wait(delay);
}


void System::Reset() {
	sys_reboot(SYS_REBOOT_COLD);
}


// The hardware-info driver fills the id bytes it has, and the rest of the twelve stay zero. A negative return means the chip has no id,
// and the zeros are returned.
System::DeviceId System::GetDeviceId() {
	DeviceId id = {};
	hwinfo_get_device_id(id.bytes, sizeof(id.bytes));
	return id;
}


// Zephyr's irq_lock returns the interrupt state before the lock (irq.h, irq_lock). Inner sections do not change the state, and the
// outermost leave restores the key of the outermost enter. A leave with no section open does nothing.
void System::CriticalSection(bool isEnable) {
	if (isEnable) {
		unsigned int key = irq_lock();
		if (criticalDepth == 0) {
			criticalKey = key;
		}

		criticalDepth = criticalDepth + 1;
	} else {
		if (criticalDepth == 0) {
			return;
		}

		criticalDepth = criticalDepth - 1;
		if (criticalDepth == 0) {
			irq_unlock(criticalKey);
		}
	}
}


bool System::IsInterrupt() {
	return k_is_in_isr();
}


#endif
