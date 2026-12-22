# IWdgAdapter

Abstract adapter for Independent Watchdog (IWDG) peripherals. Provides a hardware watchdog timer that resets the MCU if not periodically refreshed, protecting against software lockups.

Header: `#include <Adapter/IwdgAdapter.h>`

## Template Parameter

```cpp
template<typename HandleType>
class IwdgAdapter : public IAdapter;
```

## Parameters

```cpp
struct Parameters {
    uint32 minDeadlineMs = 1000;
};
```

| Field | Default | Description |
|-------|---------|-------------|
| `minDeadlineMs` | `1000` | Minimum watchdog timeout in milliseconds. The actual deadline may be slightly longer depending on available prescaler/reload combinations |

## API

| Method | Return | Description |
|--------|--------|-------------|
| `SetParameters(Parameters val)` | `ResultStatus` | Configure watchdog timeout |
| `Start()` | `void` | Start the watchdog (cannot be stopped once started) |
| `Reset()` | `void` | Refresh the watchdog counter (must be called before deadline) |
| `GetDeadlineMs()` | `uint32` | Get the actual configured deadline (ms) |
| `Deinitialization()` | `ResultStatus` | Releases the ESP32 task subscription; `notSupported` on the STM32 ports (see below) |

## Timing on STM32 G4 and G0

The G4 and G0 ports compute the prescaler (PR, 0 to 6) and the reload value (RL, 0 to 4095) from `minDeadlineMs` and the clock given to the constructor. The timeout is `4 x 2^PR x (RL + 1) / f`, the same formula as the F4 port. The default configuration is PR 0 and RL 4095, a deadline of 512 ms at 32 kHz.

- Before `Start()` the port writes no register. `SetParameters()` checks the parameters and sets the deadline that `Start()` will apply.
- `Start()` writes the start key, then waits for the update flags, writes the write-access key, the prescaler and the reload value, waits for the update flags again, and reloads the counter. The writes follow `HAL_IWDG_Init` in the vendor HAL: the start key, the write-access key, PR and RLR, then the wait. The HAL waits only after the writes, at `Drivers/HAL/Src/stm32g4xx_hal_iwdg.c` lines 188 to 225 for G4 and `Drivers/HAL/Src/stm32g0xx_hal_iwdg.c` lines 187 to 224 for G0, in the ST repositories `https://github.com/STMicroelectronics/stm32g4xx-hal-driver` and `https://github.com/STMicroelectronics/stm32g0xx-hal-driver` (`Src/` of each). The wait before the writes is added by this port.
- On a running watchdog `SetParameters()` writes the new timing in the same way and reloads the counter, so the new deadline is counted from that call.
- The bounds at 32 kHz: a `minDeadlineMs` of 1 ms gives PR 0 and RL 7, a deadline of 1 ms, and the longest deadline is 32768 ms (PR 6, RL 4095). At a clock of `f` hertz the longest deadline is 1048576 / `f` seconds. A `minDeadlineMs` above that bound, or a clock of 0, returns `invalidParameter`, and no key or register is written.
- `timeout`: `SetParameters()` returns `timeout` when an update flag is still set after its wait. The timing and the reload are written in that case too, so the caller cannot rely on the new deadline without checking the result. `Start()` has no result, so it does not report a flag that stays set.
- The wait bound of each port is the vendor's default timeout for the family. On G4 it is 6145 ms, the value of `HAL_IWDG_DEFAULT_TIMEOUT` at 32 kHz (`stm32g4xx_hal_iwdg.c` lines 129 and 130, with `LSI_VALUE` 32000 and `LSI_STARTUP_TIME` 130 us). A wait ends as soon as the flags clear, so the bound only matters when a flag never clears. On G0 it is 50 ms: the vendor's value is 49 ms at 32 kHz (`stm32g0xx_hal_iwdg.c` line 129), and 50 ms is that rounded up. The flags clear within 5 LSI periods at the largest divider, 40 ms at 32 kHz (the comment before the default timeout, lines 120 to 128 of both HAL files).
- LSI tolerance: the deadline is computed from the clock given to the constructor, 32000 Hz by default, which is the nominal LSI frequency. The real deadline is the computed one times the nominal frequency over the real one, so a fast LSI shortens it. The G4 vendor HAL states that the timeout may vary with the LSI frequency dispersion (`stm32g4xx_hal_iwdg.c` lines 52 to 53). To make `minDeadlineMs` a true minimum, pass the maximum LSI frequency of the part's datasheet to the constructor: the dividers are then computed for that clock, so for any LSI at or below it the real deadline is not below `minDeadlineMs`. The datasheet values are not checked on this page.
- `GetDeadlineMs()` returns 0 when the clock is 0, since such an object has no timeout.

## Deinitialization on STM32 G0

The STM32 G0 port returns `notSupported` from `Deinitialization()`. It calls neither hook and keeps the state, so the watchdog keeps running and `Reset()` still refreshes it. The hardware cannot be stopped once it is started, so the adapter has no peripheral to turn off.

## Deinitialization on STM32 G4

The STM32 G4 port returns `notSupported` from `Deinitialization()`. Once the IWDG is started the LSI is forced on and both cannot be disabled (`stm32g4xx_hal_iwdg.c` lines 33 to 34). The call calls no hook and keeps the state, so the watchdog keeps running, and `Reset()` and `SetParameters()` keep working.

## Deinitialization on STM32 F4

The STM32 F4 port returns `notSupported` from `Deinitialization()`. The watchdog cannot be stopped once started (the vendor's `stm32f4xx_hal_iwdg.c`: "Once the IWDG is started, the LSI is forced ON and both cannot be disabled"), so the call calls no hook and leaves the state as it is. The watchdog keeps running, and `SetParameters()` and `Reset()` keep working.

## Deinitialization on ENS 001

The ENS 001 port returns `notSupported` from `Deinitialization()`. The watchdog control register (`CMSDK_WDT`, `CTRL`) has only the reset enable (bit 1) and the interrupt enable (bit 0), and no bit stops the counter. The call calls no hook and keeps the state, so the watchdog keeps running, and `Reset()` and `SetParameters()` keep working. The adapter does not touch its clock gate (`APB_CLKEN` bit 6).

## ESP32 Port

`AIwdg` is `IwdgAdapterESP` (`Periphery/Adapter/Port/ESP32/Common/IwdgAdapterESP.h`). It is not a hardware IWDG: it uses the ESP-IDF task watchdog (TWDT). `HandleType` is `void`, so the BSP declares it as `static AIwdg mcuWatchDog;` and passes no peripheral.

- `SetParameters()` sets the TWDT timeout to `minDeadlineMs` and watches the idle task of every core, so a task that starves the CPU also trips it. A missed deadline panics, which resets the chip.
- `GetDeadlineMs()` returns `minDeadlineMs` unchanged. The TWDT has no prescaler, so there is no rounding.
- If ESP-IDF already runs the TWDT (`CONFIG_ESP_TASK_WDT_INIT`), `SetParameters()` reconfigures it. The timeout is global: it also applies to every other task subscribed to the TWDT.
- `Start()` subscribes the calling task and feeds the TWDT once. Call `Start()` from the task that will call `Reset()`. `Reset()` feeds the TWDT for the calling task only, so a call from another task does not keep this one alive.
- `Start()` subscribes the task once: a second `Start()` fails the ESP-IDF subscription and aborts through `ESP_ERROR_CHECK`. An ESP-IDF error in `Start()` or `Reset()` aborts the same way.
- `Deinitialization()` releases the task that `Start()` subscribed, with `esp_task_wdt_delete()` (`esp_system/task_wdt/task_wdt.c`), so the calling task need not be the subscribed one. The TWDT keeps running, because `SetParameters()` reconfigures it for every user. A failed release returns `error` and keeps the subscription. Without a `Start()` there is nothing to release: the call returns `notSupported` with no hook and no state change. The state stays `deinitialized` until the next successful `SetParameters()`. `Reset()` does nothing while no task is subscribed, before `Start()` and after a release, so it never reaches the ESP-IDF error and its abort.
- The demo's watchdog task is off by default (`Application::useWatchDog`), see `.demo/ESP32/Readme.md`.

## BSP Configuration Example

```cpp
// Bsp.h
class Bsp {
public:
    static AIwdg mcuWatchDog;
};

// Bsp.cpp
AIwdg Bsp::mcuWatchDog = { IWDG, 32000 }; // IWDG peripheral, LSI clock = 32kHz
```

## Usage Example

```cpp
Bsp::mcuWatchDog.SetParameters({
    .minDeadlineMs = 2000 // 2 second timeout
});
Bsp::mcuWatchDog.Start();

// Main loop must call Reset() periodically
while (true) {
    // Application logic
    Bsp::mcuWatchDog.Reset();
}
```

> **Warning:** Once started, the IWDG cannot be stopped. A reset occurs if `Reset()` is not called within the deadline period.
