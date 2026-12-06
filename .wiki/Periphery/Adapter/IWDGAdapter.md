# IWDGAdapter

Abstract adapter for Independent Watchdog (IWDG) peripherals. Provides a hardware watchdog timer that resets the MCU if not periodically refreshed, protecting against software lockups.

Header: `#include <Adapter/IWDGAdapter.h>`

## Template Parameter

```cpp
template<typename HandleType>
class IWDGAdapter : public IAdapter;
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

## Deinitialization

The STM32 G0 port returns `notSupported` from `Deinitialization()`. It calls neither hook and keeps the state, so the watchdog keeps running and `Reset()` still refreshes it. The hardware cannot be stopped once it is started, so the adapter has no peripheral to turn off.

## Deinitialization

The STM32 F4 port returns `notSupported` from `Deinitialization()`. The watchdog cannot be stopped once started (the vendor's `stm32f4xx_hal_iwdg.c`: "Once the IWDG is started, the LSI is forced ON and both cannot be disabled"), so the call calls no hook and leaves the state as it is. The watchdog keeps running, and `SetParameters()` and `Reset()` keep working.

## Deinitialization on ENS 001

The ENS 001 port returns `notSupported` from `Deinitialization()`. The watchdog control register (`CMSDK_WDT`, `CTRL`) has only the reset enable (bit 1) and the interrupt enable (bit 0), and no bit stops the counter. The call calls no hook and keeps the state, so the watchdog keeps running, and `Reset()` and `SetParameters()` keep working. The adapter does not touch its clock gate (`APB_CLKEN` bit 6).

## ESP32 Port

`AIWDG` is `IWDGAdapterESP` (`Periphery/Adapter/Port/ESP32/Common/IWDGAdapterESP.h`). It is not a hardware IWDG: it uses the ESP-IDF task watchdog (TWDT). `HandleType` is `void`, so the BSP declares it as `static AIWDG mcuWatchDog;` and passes no peripheral.

- `SetParameters()` sets the TWDT timeout to `minDeadlineMs` and watches the idle task of every core, so a task that starves the CPU also trips it. A missed deadline panics, which resets the chip.
- `GetDeadlineMs()` returns `minDeadlineMs` unchanged. The TWDT has no prescaler, so there is no rounding.
- If ESP-IDF already runs the TWDT (`CONFIG_ESP_TASK_WDT_INIT`), `SetParameters()` reconfigures it. The timeout is global: it also applies to every other task subscribed to the TWDT.
- `Start()` subscribes the calling task and feeds the TWDT once. Call `Start()` from the task that will call `Reset()`. `Reset()` feeds the TWDT for the calling task only, so a call from another task does not keep this one alive.
- `Start()` subscribes the task once: a second `Start()` fails the ESP-IDF subscription and aborts through `ESP_ERROR_CHECK`. An ESP-IDF error in `Start()` or `Reset()` aborts the same way.
- `Deinitialization()` releases the task that `Start()` subscribed, with `esp_task_wdt_delete()` (`esp_system/task_wdt/task_wdt.c`), so the calling task need not be the subscribed one. The TWDT keeps running, because `SetParameters()` reconfigures it for every user. A failed release returns `error` and keeps the subscription. Without a `Start()` there is nothing to release: the call returns `notSupported` with no hook and no state change. The state stays `deinitialized` until the next successful `SetParameters()`. After a release, `Reset()` from the released task finds no subscription and aborts through `ESP_ERROR_CHECK`, so the BSP must stop calling `Reset()` before it calls `Deinitialization()`.
- The demo's watchdog task is off by default (`Application::useWatchDog`), see `.demo/ESP32/README.md`.

## BSP Configuration Example

```cpp
// BSP.h
class BSP {
public:
    static AIWDG mcuWatchDog;
};

// BSP.cpp
AIWDG BSP::mcuWatchDog = { IWDG, 32000 }; // IWDG peripheral, LSI clock = 32kHz
```

## Usage Example

```cpp
BSP::mcuWatchDog.SetParameters({
    .minDeadlineMs = 2000 // 2 second timeout
});
BSP::mcuWatchDog.Start();

// Main loop must call Reset() periodically
while (true) {
    // Application logic
    BSP::mcuWatchDog.Reset();
}
```

> **Warning:** Once started, the IWDG cannot be stopped. A reset occurs if `Reset()` is not called within the deadline period.
