# Zephyr port

The Zephyr port runs VHAL on any chip that Zephyr supports, with no chip named in the library. The folder is `Periphery/Adapter/Port/Zephyr/`: `Platform.h` includes Zephyr's kernel, interrupt, reboot and hardware-info headers, `Adapter.h` includes the adapters, and `System.cpp` implements `System` on the kernel.

## Selecting the port

| Macro | Meaning |
|-------|---------|
| `VHAL_ZEPHYR` | The Zephyr port (`VHAL.h` includes `Adapter/Port/Zephyr/Platform.h` and `Adapter.h`) |

The port is single-core. Its critical section masks one core's interrupts, so `System.cpp` stops the build with `#error` under `CONFIG_SMP`.

## Adding VHAL to an application

VHAL is a Zephyr module. The repository root holds `zephyr/module.yml`, `zephyr/Kconfig` and `zephyr/CMakeLists.txt`.

1. The application's `prj.conf` sets C++23 and VHAL:

   ```
   CONFIG_CPP=y
   CONFIG_STD_CPP23=y
   CONFIG_VHAL=y
   ```

   `CONFIG_VHAL` depends on `CONFIG_STD_CPP23`. Zephyr 4.5 makes the standard a choice, and a module cannot select a choice member, so without C++23 Kconfig refuses `CONFIG_VHAL`. The module also selects the full C++ library, `HWINFO` and `REBOOT`.

2. The application's `CMakeLists.txt` sets the module and the folder of its `VHALConfig.h` before `find_package(Zephyr)`:

   ```cmake
   list(APPEND ZEPHYR_EXTRA_MODULES "<VHAL checkout>")
   set(VHAL_CONFIG_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src")
   find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
   ```

   When `CONFIG_VHAL` is set and `VHAL_CONFIG_DIR` is not, the configure stops with a message that names the variable.

3. `VHALConfig.h` in that folder defines `VHAL_ZEPHYR`. It never defines `VHAL_RUNTIME` or `VHAL_SYSTEM_CONSOLE_RUNTIME`, because Zephyr owns the C runtime.

The module passes `VHAL_CONFIG_DIR`, `Periphery` and `Common` as include paths, so the application and the module both find `VHALConfig.h` and VHAL's headers.

## System

| Function | Zephyr |
|----------|--------|
| `GetTick` and `GetMs` | `k_uptime_get()`. The tick is one millisecond |
| `GetTick32` | `k_uptime_get_32()`, the low word of the uptime |
| `GetCoreTick` | `k_cycle_get_32()` |
| `GetCoreClock` | `sys_clock_hw_cycles_per_sec()` |
| `InitDelayUs` | Returns true. Zephyr's cycle counter needs no start-up |
| `DelayUs` | `k_busy_wait()` |
| `DelayMs` | In a thread, `k_msleep()`. In an interrupt, or before the kernel starts, `k_busy_wait()` in chunks of one second |
| `Reset` | `sys_reboot(SYS_REBOOT_COLD)` |
| `GetDeviceId` | `hwinfo_get_device_id()` into the twelve bytes. Bytes the chip does not fill stay zero |
| `CriticalSection` | `irq_lock()` and `irq_unlock()`. Only the outermost enter keeps its key, so sections nest |
| `IsInterrupt` | `k_is_in_isr()` |

`System::Init()` runs `InitDelayUs()` and then `InitPlatform()`. It must run before the first `DelayMs` in an interrupt or a thread, because `InitPlatform()` sets the delay handle.

### The tick

`System::GetTick32()` reads `k_uptime_get_32()` directly. The other ports keep a `tickLow` word that their SysTick handler writes; the Zephyr port has no such word and no timer, because the kernel already holds the uptime.

## Console

With `VHAL_SYSTEM_CONSOLE` defined, `InitPlatform()` sets the console's write handler to `printk("%.*s", ...)`, so every `Console` write reaches the console that Zephyr configures. The read handler returns -1: input is not read on this port.

## Adapters

| Adapter | Option | What it needs |
|---------|--------|---------------|
| `ABle` (`BleAdapterZephyr`) | `CONFIG_VHAL_BLE` | The roles as Zephyr's options (`CONFIG_BT_PERIPHERAL`, `CONFIG_BT_CENTRAL`, ...), see [BleAdapter, Zephyr Port](../../BleAdapter.md#zephyr-port) |

The other adapters are not in the port yet. An application uses Zephyr's own drivers for its pins, buses and timers.

## Not on Zephyr

- **`System::TickHandler()`.** The port does not define it, so a call to it fails to link. The tick is the kernel's uptime.
- **`SystemCoreClock`.** `GetCoreClock()` returns the kernel's clock rate, and the variable is not defined on this port.
- **The runtime defines.** `VHAL_RUNTIME` and `VHAL_SYSTEM_CONSOLE_RUNTIME` are not used, so VHAL defines no `_write` or `_read`. Zephyr's C library provides the output path.
- **`assert_failed`.** It is defined only under `USE_FULL_ASSERT`, a macro of the other ports' build systems.
