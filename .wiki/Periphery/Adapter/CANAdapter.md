# CANAdapter

Abstract adapter for CAN controllers. Classic CAN 2.0A and 2.0B run on every port. CAN FD runs on the FDCAN ports (STM32 G0 and G4) only. The port derives the bit timing from the kernel clock given to the constructor, the bit rate and the sample point. Received frames go to a hardware FIFO, or to `onReceive` when that callback is set. The application calls `IrqHandler()` from each interrupt vector of the controller.

Header: `#include <Adapter/CANAdapter.h>`

## Template Parameter

```cpp
template<typename HandleType>
class CANAdapter : public IAdapter;
```

`HandleType` is the controller register structure: `CAN_TypeDef` on the bxCAN ports (F1, F4) and `FDCAN_GlobalTypeDef` on the FDCAN ports (G0, G4).

The constructor takes the controller handle and the kernel clock in hertz: `CANAdapter(HandleType *can, uint32 kernelClockHz)`. The default constructor leaves the handle null. The ports return `noInit` from every operation that checks the handle while it is null.

## Parameters

```cpp
struct Parameters {
    Mode mode = Mode::Normal;
    uint32 nominalBitrate = 500000;
    uint32 dataBitrate = 0;
    uint16 samplePointPermille = 875;
    bool automaticRetransmission = true;
    bool automaticBusOffRecovery = true;
};
```

| Field | Default | Description |
|-------|---------|-------------|
| `mode` | `Mode::Normal` | Controller mode, see [Enums](#enums) |
| `nominalBitrate` | `500000` | Bit rate of the arbitration phase, in bits per second. For classic CAN it is the bit rate of the whole frame |
| `dataBitrate` | `0` | Bit rate of the CAN FD data phase. `0` means classic CAN only, and `Send()` refuses FD frames |
| `samplePointPermille` | `875` | Sample point of the nominal and the data bit, in tenths of a percent. `875` is 87.5 % |
| `automaticRetransmission` | `true` | Resend a frame that lost arbitration or met an error, until it is sent or aborted |
| `automaticBusOffRecovery` | `true` | Leave bus-off by itself. When `false`, the application calls `RecoverFromBusOff()` |

On every port the bit rate error is at most 0.5 %, and the sample point is within 20 permille of the request. A request that cannot meet both is refused with `invalidParameter`.

Port limits:

- F1 and F4: a non-zero `dataBitrate` makes `SetParameters()` return `notSupported`. CAN FD is not built on these ports.
- G0 and G4: `nominalBitrate` up to 1 Mbit/s and `dataBitrate` up to 8 Mbit/s. A `samplePointPermille` of 0, or 1000 and above, is refused with `invalidParameter`. Transmitter delay compensation is on for data bit rates of 1 Mbit/s and above, when its offset is 127 or less.

## Enums

| Enum | Values | Description |
|------|--------|-------------|
| `Mode` | `Normal` | Normal operation |
| `Mode` | `ListenOnly` | Receives and acknowledges nothing, sends nothing: bus monitoring |
| `Mode` | `InternalLoopback` | Transmitted frames are received back inside the controller. The TX pin stays recessive and the bus is not touched. For tests without a transceiver |
| `Mode` | `ExternalLoopback` | As `InternalLoopback`, but the frames are also driven onto the TX pin |
| `BusState` | `Stopped`, `ErrorActive`, `ErrorPassive`, `BusOff` | Bus state of the controller. `GetBusState()` returns `Stopped` while the controller is not started |
| `Error` | `Stuff`, `Form`, `Acknowledge`, `BitRecessive`, `BitDominant`, `Crc` | A bus error that the controller reports. The port maps the error code of the controller to one of these values |
| `Error` | `ReceiveOverrun` | A frame passed a filter, but the receive FIFO was full, so the frame is lost |
| `Error` | `TransmitFailed` | A frame was not sent: arbitration was lost with automatic retransmission off, or an error occurred during transmission |
| `Error` | `Unknown` | An error code that the port does not map |

## Frame and Filter

`Frame` carries one CAN frame:

| Field | Description |
|-------|-------------|
| `id` | 11-bit identifier, or 29-bit when `extended` is `true` |
| `extended` | Extended identifier |
| `remote` | Remote transmission request. Classic CAN only |
| `fd` | CAN FD frame. Only the FDCAN ports accept it, and only with a `dataBitrate` above 0 |
| `bitRateSwitch` | The data phase of an FD frame runs at `dataBitrate`. The G0 and G4 ports refuse it on a classic frame |
| `length` | Data bytes. Classic: 0 to 8. FD: 0 to 8, 12, 16, 20, 24, 32, 48 or 64. `Send()` refuses other lengths instead of padding them |
| `data` | Payload, 64 bytes. The first `length` bytes are used |
| `timestamp` | Receive time in the port's timestamp unit, which is bit times on STM32. `0` when the port has none. The STM32 value is 16 bits and wraps every 65536 bit times |

`Filter` accepts a frame when `(frame.id & mask) == (id & mask)` and the identifier type matches. `ErrorCounters` holds `transmit` and `receive`, the transmit and receive error counters of the controller.

## API

| Method | Return | Description |
|--------|--------|-------------|
| `SetParameters(Parameters val)` | `ResultStatus` | Stops the controller, applies the mode, the timing and the options, and leaves it stopped. The adapter is initialized after `ok` |
| `GetParameters()` | `const Parameters&` | The stored parameters |
| `Start()` | `ResultStatus` | Joins the bus, after 11 recessive bits, with the current parameters and filters |
| `Stop()` | `ResultStatus` | Leaves the bus. Frames waiting in the transmit slots are aborted |
| `SetFilter(uint8 index, const Filter& filter)` | `ResultStatus` | Sets acceptance filter `index` |
| `ClearFilter(uint8 index)` | `ResultStatus` | Clears acceptance filter `index` |
| `GetFilterCount(bool extended)` | `uint8` | Number of filters for one identifier type |
| `Send(const Frame& frame)` | `ResultStatus` | Places the frame in a free transmit slot and returns. Callable from an interrupt |
| `CanSend()` | `bool` | `true` when `Send()` would find a free slot |
| `Receive()` | `Result<Frame>` | Takes the oldest frame from the receive FIFO |
| `GetBusState()` | `BusState` | Current bus state |
| `GetErrorCounters()` | `ErrorCounters` | Current transmit and receive error counters |
| `RecoverFromBusOff()` | `ResultStatus` | Starts the bus-off recovery when `automaticBusOffRecovery` is `false` |
| `SetOnReceive(handler)` | `void` | Replaces `onReceive`, see [Callbacks](#callbacks) |
| `SetOnTransmitComplete(handler)` | `void` | Replaces `onTransmitComplete` |
| `SetOnBusStateChanged(handler)` | `void` | Replaces `onBusStateChanged` |
| `SetOnError(handler)` | `void` | Replaces `onError` |
| `IrqHandler()` | `void` | Call from each interrupt vector of the controller |

`GetFilterCount()` ignores the identifier type on F1 and F4, because the banks are shared by both types. On G0 and G4 it returns 28 standard filters and 8 extended filters.

## Statuses

| Operation | Status | Meaning |
|-----------|--------|---------|
| `SetParameters()` | `ok` | The controller is stopped with the new parameters and timing |
| | `notReady` | The clock of the controller is off |
| | `invalidParameter` | No timing meets the bit rate and sample point limits. On G0 and G4 also a nominal bit rate of 0 or above 1 Mbit/s, a data bit rate above 8 Mbit/s, or a sample point of 0 or 1000 and above |
| | `notSupported` | F1 and F4: a non-zero `dataBitrate`. F1 and F4: a handle the port does not know |
| | `busy` | F1 only: the USB device shares the packet memory with bxCAN, and the USB clock is on |
| | `timeout` | The controller did not enter initialization mode |
| | other | The status of the `beforePeripheryInitialization` hook is returned as it is |
| `Start()` | `ok` | The controller runs. Calling it again while it runs returns `ok` |
| | `noInit` | The adapter is deinitialized, or `SetParameters()` has not succeeded |
| | `notReady` | The clock of the controller is off |
| | `timeout` | The controller did not leave initialization mode |
| `Stop()` | `ok` | The controller is stopped. Calling it on a stopped controller returns `ok` |
| | `noInit` | The adapter is deinitialized |
| | `notReady` | The clock of the controller is off |
| | `timeout` | F1 and F4: the controller did not enter initialization mode. G0 and G4: the transmit FIFO did not empty in time. On G0 and G4 the controller is still stopped |
| `SetFilter()` | `ok` | The filter is set |
| | `noInit` | The adapter is deinitialized |
| | `notReady` | The clock of the controller is off |
| | `outOfRange` | F1 and F4: `index` is beyond the filter banks of the controller. G0 and G4: `index` is beyond 28 standard filters, or beyond 8 extended filters for an extended filter |
| | `invalidParameter` | The identifier or the mask is above the range of the identifier type |
| | `busy` | F1 and F4 only: the controller is started. G0 and G4 write the filter RAM while the controller runs, so they never return `busy` here |
| `ClearFilter()` | `ok` | The filter is cleared |
| | `noInit` | The adapter is deinitialized |
| | `notReady` | The clock of the controller is off |
| | `outOfRange` | F1 and F4: `index` is beyond the filter banks. G0 and G4: `index` is beyond the 28 standard filters. On G0 and G4 the extended filter at the same index is cleared too, when there is one |
| | `busy` | F1 and F4 only: the controller is started |
| `Send()` | `ok` | The frame is placed in a transmit slot |
| | `noInit` | The adapter is deinitialized |
| | `notReady` | The controller is not started |
| | `invalidParameter` | An FD frame, on F1 and F4. A length the frame type does not allow. An identifier above the range of its type. On G0 and G4 also an FD frame without a data bit rate, a remote FD frame, an FD length that is not allowed, and a classic frame with `bitRateSwitch` |
| | `busy` | Every transmit slot is taken |
| `Receive()` | `ok` | The oldest frame of the FIFO |
| | `noInit` | The adapter is deinitialized |
| | `notReady` | The clock of the controller is off |
| | `notAvailable` | The FIFO is empty, or `onReceive` is set. A frame that arrives while `onReceive` is set goes to the callback, not to the FIFO |
| `RecoverFromBusOff()` | `ok` | The controller left bus-off and waits for the recovery |
| | `noInit` | The adapter is deinitialized |
| | `notReady` | The clock of the controller is off, or the bus state is not `BusOff` |
| | `timeout` | The controller did not leave initialization mode in time |

`CanSend()` returns `false` while the controller is not started. `GetBusState()` returns `Stopped` while it is not started. `GetErrorCounters()` returns zero counters when the port cannot read the controller, and `IrqHandler()` does nothing while the clock of the controller is off.

After a successful `Deinitialization()`, `Start()`, `Stop()`, `SetFilter()`, `ClearFilter()`, `Send()`, `Receive()` and `RecoverFromBusOff()` return `noInit` until the next successful `SetParameters()`.

## Callbacks

| Callback | Type | Description |
|----------|------|-------------|
| `onReceive` | `Callback::Function<void(const Frame& frame)>` | Runs in interrupt context for each frame that passes a filter, when it is set. The frame is valid only during the call |
| `onTransmitComplete` | `Callback::Function<void()>` | A frame placed by `Send()` was sent and acknowledged by another node. On G0 and G4 `Stop()` also raises it for the frames that were sent before the stop |
| `onBusStateChanged` | `Callback::Function<void(BusState state)>` | Runs when the bus state changes. The port checks the state in its status interrupt and in its own start, stop, parameter and recovery calls |
| `onError` | `Callback::Function<void(Error error)>` | Runs in interrupt context for a bus error reported by the status interrupt, for a receive FIFO overrun (`ReceiveOverrun`), and for a frame that was not sent (`TransmitFailed`) |

Every callback is a `Callback::Function`. A stored lambda holds at most two pointers' worth of trivially copyable state. See [IAdapter](IAdapter.md#callbacks).

Replace a callback while its interrupt may run with its setter: `SetOnReceive(handler)`, `SetOnTransmitComplete(handler)`, `SetOnBusStateChanged(handler)` and `SetOnError(handler)`. See [Changing a callback while its interrupt may run](IAdapter.md#changing-a-callback-while-its-interrupt-may-run). On F1 and F4 `SetOnReceive()` also switches the FIFO 0 interrupt on or off, so a plain assignment to `onReceive` does not do that. Use the setter for every change of `onReceive`.

## BSP Duties

The adapter never configures the RCC clock tree or the NVIC, and it never selects the pins. The BSP does these before the adapter is used:

- Enable the APB1 clock of the controller. The port checks the bit and returns `notReady` while it is off.
- Pass the kernel clock of the controller, in hertz, to the constructor. The bit timing is computed from it. On F1 this is the APB1 clock. On G0 and G4 the FDCAN kernel clock, after the divider.
- Put the TX and RX pins in the alternate function of the controller.
- Enable every interrupt vector of the controller and call `IrqHandler()` from each of them.
- Call `Stop()` before the clock of the controller is switched off. With the clock off, `IrqHandler()` cannot clear a flag.

## Deinitialization

`Deinitialization()` takes the controller off the bus and turns its interrupts off. It does not reset the controller through RCC. The BSP's `afterPeripheryDeinitialization` turns off the clock, the pins and the NVIC vectors. The destructor calls `Deinitialization()` only for an initialized adapter.

### F1 (bxCAN)

`Deinitialization()` aborts the pending transmit requests, requests initialization mode, then requests sleep mode and waits for the acknowledge. It clears the interrupt enable register, so no interrupt of the controller stays on, and it resets the cached bus state to `Stopped`. The filter banks, the bit timing and the APB1 clock are not written. The call returns `notReady` with nothing changed when the APB1 clock is off. It returns `timeout` when the sleep request is not acknowledged in time. The interrupts are then still on, and the call can be repeated. The after-hook runs only on success. See [CANAdapterF1](Port/STM32/F1/CANAdapterF1.md).

### F4 (bxCAN)

`Deinitialization()` checks the instance and the clock first. It aborts the pending transmit requests of all three mailboxes, enters initialization mode, then requests sleep mode and waits for it. It clears the interrupt enable register and resets the cached bus state to `Stopped`. The before-hook runs first, and a failing hook changes nothing. The filter banks are not written, because the banks of CAN2 live in the registers of CAN1. The RCC reset and the NVIC lines stay with the BSP.

### G0 and G4 (FDCAN)

`Deinitialization()` runs the before-hook, checks the instance and the clock, and stops the controller. `Stop()` cancels the queued frames and leaves the bus. The port then enters initialization mode and sets `CCCR.CCE`, so the configuration is locked. It clears the interrupt enables and the interrupt lines of the instance, and resets the cached bus state to `Stopped`. Nothing is reset through RCC, because the FDCAN clock and the reset bit are shared by every instance.

The message RAM is not written, so the filters and the element words of the other instances stay as they are. G0 keeps its software state of the message RAM (`filterRamReady`) and the transmit serial numbers. G4 clears them, so the state goes back to that of a fresh adapter. Both ports keep the stored parameters.

## Ports

| Family | Controller | Port page |
|--------|-----------|-----------|
| STM32 F1 | bxCAN, CAN1 on every part and CAN2 on the connectivity line | [CANAdapterF1](Port/STM32/F1/CANAdapterF1.md) |
| STM32 F4 | bxCAN, CAN1 and CAN2 share 28 filter banks | No port page yet |
| STM32 G0 | FDCAN1, classic CAN and CAN FD | No port page yet |
| STM32 G4 | FDCAN, classic CAN and CAN FD | No port page yet |
| ESP32, ENS | None in this tree | None |

The header comment names the ESP32 TWAI controller as a target of this contract. No ESP32 port of it exists in this tree.

F4 is classic CAN only. G0 and G4 are the FDCAN ports, and the only ports that accept CAN FD frames.
