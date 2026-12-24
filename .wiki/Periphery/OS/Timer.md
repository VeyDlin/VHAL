# Timer

Software timer built on top of a thread. Fires `Execute()` (or an `onTick` callback) after a configurable interval. Supports one-shot and periodic (auto-reload) modes.

Unlike FreeRTOS software timers, VHAL timers are full threads — they can call blocking APIs (`Sleep`, `WaitForSignal`, `Mutex::Lock`, etc.) inside the timer callback.

## Variants

| Class | Stack | Callback style |
|-------|-------|----------------|
| `TimerStatic<N>` | Static | Override `Execute()` |
| `Timer<N>` | Dynamic | Override `Execute()` |
| `TimerHandleStatic<N>` | Static | Set `onTick` callback (no subclassing needed) |
| `TimerHandle<N>` | Dynamic | Set `onTick` callback (no subclassing needed) |

## Inheritance-Based Timer

Subclass and override `Execute()`:

```cpp
class HeartbeatTimer: public OS::TimerStatic<128> {
public:
    void Execute() override {
        Bsp::ledPin.Toggle();
    }
};

// Setup:
HeartbeatTimer heartbeat;
heartbeat.interval = 500ms;
heartbeat.autoReload = true;

Rtos::CreateThread(heartbeat, ThreadPriority::normal, "heartbeat");
// After Rtos::Start(), from another thread:
heartbeat.Start();
```

## Callback-Based Timer

No subclassing — set the `onTick` lambda:

```cpp
OS::TimerHandleStatic<128> watchdogTimer;
watchdogTimer.interval = 5s;
watchdogTimer.autoReload = true;
watchdogTimer.onTick = []() {
    Bsp::watchdog.Reset();
};

Rtos::CreateThread(watchdogTimer, ThreadPriority::realtime, "wdt");
// After Rtos::Start(), from another thread:
watchdogTimer.Start();
```

## Properties

| Property | Type | Default | Description |
|----------|------|---------|-------------|
| `interval` | `std::chrono::milliseconds` | `1s` | Time between ticks |
| `autoReload` | `bool` | `false` | `true` = periodic, `false` = one-shot (stops after first tick) |

## Methods

| Method | Description |
|--------|-------------|
| `Start()` | Start a stopped timer, and wake its thread. A timer that is running or restarting does nothing |
| `Stop()` | Stop the timer. The thread waits for the next `Start()` at its next pass, and an `Execute()` that is running ends first |
| `Restart()` | Reset the interval counter without stopping. Only a running timer restarts; a stopped one does nothing |

The calls may come from another thread or from an interrupt. The timer must have been created with `Rtos::CreateThread` before its first call. A one-shot timer that is stopped or restarted during its `Execute()` keeps that change: the end of the run does not overwrite it.

## One-Shot Timer

With `autoReload = false`, the timer fires once and then stops automatically:

```cpp
OS::TimerHandleStatic<128> delayedAction;
delayedAction.interval = 3s;
delayedAction.autoReload = false;
delayedAction.onTick = []() {
    Bsp::motor.Enable();
};
// ...
delayedAction.Start(); // motor enables after 3 seconds, timer stops
```

## How It Works Internally

The timer is a thread that runs an infinite loop:
1. Read the state (Run / Stoped / Restart) under the critical section
2. If Stoped: wait for the signal that `Start()` sends, then read the state again. A signal that comes before the wait stays pending
3. If Run: sleep for `interval`, then call `Execute()` if the state is still Run. A one-shot timer then becomes Stoped, unless a call changed the state during `Execute()`
4. If Restart: set Run and start the interval again

Because it's a real thread, the timer respects priorities and can be preempted by higher-priority tasks. The interval accuracy depends on the RTOS tick resolution and the task priority.

## Enable

Add to `VHALConfig.h`:

```cpp
#define VHAL_RTOS_TIMER
```
