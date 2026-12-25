# Thread

Base class for RTOS tasks. Inherit from `ThreadStatic<StackSize>` and override `Execute()` to define the task body.

## ThreadStatic vs Thread

| Type | Stack allocation | Use case |
|------|-----------------|----------|
| `ThreadStatic<N>` | Static (`std::array` on the object) | Most tasks — no heap, no fragmentation |
| `Thread<N>` | Dynamic (allocated by FreeRTOS) | When task storage should be allocated by the RTOS; `N` is still a compile-time size |

`N` is the stack size in the kernel's own unit: **words** in FreeRTOS and Zephyr (128 words = 512 bytes on a 32-bit MCU), and **bytes** in the FreeRTOS of ESP-IDF. Code that runs on more than one of them writes `ThreadStatic<OS::StackWords(512)>`, which is a stack of 512 words on every port. The table below is in words.

| `N` | Enum | Typical use |
|-----|------|-------------|
| 128 | `StackDepth::minimal` | Simple GPIO toggle, watchdog reset |
| 256 | `StackDepth::medium` | UART/SPI communication, basic logic |
| 512 | `StackDepth::big` | String processing, complex state machines |
| 1024 | `StackDepth::biggest` | Heavy computation, large local buffers |

If your task crashes or behaves erratically, try increasing the stack size first.

## Creating a Task

A task is a class that inherits `ThreadStatic<N>` and overrides `Execute()`. The `Execute()` method is the task's entry point — it should contain an infinite loop, because returning from it is undefined behavior.

```cpp
class BlinkTask: public OS::ThreadStatic<128> {
public:
    void Execute() override {
        Bsp::ledPin.SetParameters({ AGpio::Mode::Output });

        while (true) {
            Bsp::ledPin.Toggle();
            Sleep(500ms);
        }
    }
};
```

Register the task in `Application`:

```cpp
BlinkTask blinkTask;
Rtos::CreateThread(blinkTask, ThreadPriority::normal, "blink");
Rtos::Start();
```

## Sleep

Suspends the current thread for a duration. Other threads continue running.

```cpp
Sleep(100ms);
Sleep(2s);
Sleep(50ms);
```

Uses C++ chrono literals. The actual resolution depends on the RTOS tick rate (typically 1ms).

## SleepUntil

For periodic tasks where you need consistent timing regardless of how long the work takes:

```cpp
void Execute() override {
    while (true) {
        auto start = /* ... */;
        DoWork(); // takes variable time
        SleepUntil(10ms); // next wakeup is exactly 10ms from last wakeup
    }
}
```

`Sleep(10ms)` would drift because the delay starts *after* `DoWork()` finishes. `SleepUntil(10ms)` compensates for the execution time and maintains a fixed period.

## Signals

Signals are lightweight notifications between threads or from ISRs to threads. They use FreeRTOS task notifications internally — no extra objects needed.

### Sending a signal (from another thread or ISR)

```cpp
blinkTask.Signal();
```

This is ISR-safe — the wrapper automatically detects if called from an interrupt and uses the appropriate FreeRTOS API (`xTaskNotifyFromISR` with `portYIELD_FROM_ISR`).

### Waiting for a signal

```cpp
void Execute() override {
    while (true) {
        WaitForSignal();          // waits up to the default timeout of 1000 ms
        Bsp::ledPin.Toggle();
    }
}
```

### With timeout and mask

```cpp
tTaskEventMask bits = WaitForSignal(500ms, 0b00000011);
if (bits & 0b01) {
    // event A happened
}
if (bits & 0b10) {
    // event B happened
}
```

The mask allows selective signaling — different bits can represent different events. The default mask is `0b010101010`.

## Suspend / Resume

Manually pause and resume a thread:

```cpp
task.Suspend(); // pauses the thread immediately
// ...
task.Resume();  // resumes from where it was suspended
```

`Resume()` is ISR-safe — it uses `xTaskResumeFromISR` when called from an interrupt handler.

## Unused stack

`GetUnusedStackBytes()` gives the bytes of the thread's stack that have never been used, as a `Result<uint32>`. It is the stack's high-water mark: the lowest the free part of the stack has been since the thread started.

```cpp
Result<uint32> unused = blinkTask.GetUnusedStackBytes();
if (unused.IsOk() && unused.Value() < 256U) {
    // less than 256 bytes were free at the deepest point: raise the depth
}
```

| Result | Meaning |
|--------|---------|
| `ok` with the count | The bytes that have never been used. Each port's count is described below |
| `noInit` | The thread was not created, so it has no stack |
| `notSupported` | The port or its configuration does not measure stacks |
| `error` | The kernel refused the count (Zephyr) |

- **FreeRTOS** gives `uxTaskGetStackHighWaterMark` in words, times the size of a word. It needs `INCLUDE_uxTaskGetStackHighWaterMark` set to 1 in `FreeRTOSConfig.h`; otherwise the result is `notSupported`. The kernel fills a stack with a pattern when the task is made, so the mark is exact.
- **Zephyr** gives `k_thread_stack_space_get`. It needs `CONFIG_THREAD_STACK_INFO`, which `VHAL_RTOS` selects. The count reads the stack's fill pattern, so it is exact only with `CONFIG_INIT_STACKS=y`. On `native_sim` the threads run on host stacks and the count does not follow the Zephyr stack, so it does not show the use of a thread there.
- **Host** gives `notSupported` for every thread: the threads run on the host's own stacks, which the port does not measure.

A count is a measurement of the past, not a bound: a path that was not run is not in it. Measure after the device has run its load, and keep the margin the load needs.

## Complete Example

A task that reads a sensor every second and sends data through a UART:

```cpp
class SensorTask: public OS::ThreadStatic<256> {
public:
    void Execute() override {
        Bsp::consoleSerial.SetParameters({ .baudRate = 115200 });

        while (true) {
            float temperature = ReadSensor();

            char buffer[32];
            int len = snprintf(buffer, sizeof(buffer), "T=%.1f\r\n", temperature);
            Bsp::consoleSerial.WriteString(std::string_view(buffer, len));

            SleepUntil(1s);
        }
    }

private:
    float ReadSensor() {
        // Read ADC, convert to temperature
        return 25.0f;
    }
};
```
