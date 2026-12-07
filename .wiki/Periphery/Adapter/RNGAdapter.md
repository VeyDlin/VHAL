# RNGAdapter

Abstract adapter for a true random number generator, a hardware entropy source. `Read()` returns one 32-bit word. It blocks until the hardware has a word, for at most `Parameters::timeoutMs`. A port whose source can fail at run time reports the failure as an error. It never returns a weak value.

Header: `#include <Adapter/RNGAdapter.h>`

## Template Parameter

```cpp
template<typename HandleType>
class RNGAdapter : public IAdapter;
```

`HandleType` is the generator register structure, `RNG_TypeDef` on the STM32 ports. The constructor takes the generator: `RNGAdapter(HandleType *rng)`.

## Parameters

```cpp
struct Parameters {
    uint32 timeoutMs = 10;
};
```

| Field | Default | Description |
|-------|---------|-------------|
| `timeoutMs` | `10` | Upper limit for one `Read()`, in milliseconds. A healthy STM32 generator gives a word in about 40 RNG clock cycles |

## API

| Method | Return | Description |
|--------|--------|-------------|
| `SetParameters(Parameters val)` | `ResultStatus` | Enables the source and checks it once. The adapter is initialized after `ok` |
| `GetParameters()` | `const Parameters&` | The stored parameters |
| `Read()` | `Result<uint32>` | One 32-bit random word |
| `Fill(std::span<uint8> buffer)` | `ResultStatus` | Fills the buffer with random bytes from `Read()`. The base class implements it, and the ports do not override it |
| `Deinitialization()` | `ResultStatus` | Resets the generator. See [Deinitialization](#deinitialization) |

`Fill()` takes the bytes of each word from the lowest byte up. It stops at the first error, and it returns that error. The bytes written before the error are random, and the rest of the buffer is unchanged.

## Statuses

| Operation | Status | Meaning |
|-----------|--------|---------|
| `SetParameters()` | `ok` | The source runs, and the error flags are cleared |
| | `invalidParameter` | The adapter has no generator handle |
| | `notReady` | The bus clock of the generator is off |
| | other | The status of the `beforePeripheryInitialization` or `afterPeripheryInitialization` hook is returned as it is |
| `Read()` | `ok` | One random word. The value is in the `Result` |
| | `noInit` | `SetParameters()` has not succeeded, or the adapter is deinitialized |
| | `timeout` | No word was ready within `timeoutMs` |
| | `invalidData` | The hardware reported a seed or clock error. The port has discarded the word and restarted the source. The next `Read()` may succeed |
| `Fill()` | `ok` | The buffer is full |
| | `noInit` | The adapter is deinitialized, or `Read()` returns `noInit` |
| | other | The first error of `Read()`, as it is |

`Read()` checks the error flags before it checks the data-ready flag, because a word can be ready while a seed error is active, and that word has no entropy.

## Error Handling

The seed error and the clock error stop the output, so the word in the data register is never returned. `Read()` clears the seed and clock error flags. It then disables and enables the generator, which is the restart that the ST HAL recommends for a seed error, and it returns `invalidData`. A clock error clears only when the clock is fixed. A restart while it persists does no harm.

The F4 generator has no clock error detection, so the port skips that setting on the F4 family. The port compiles the setting in only where the register is defined.

The port never sets the interrupt enable bit. `Read()` polls the data-ready flag against `System::GetMs()` instead, because an enabled interrupt would fire on every word and keep the core in the handler until someone reads the word.

## Callbacks

The contract has no callbacks and no setters.

The ports have an `IrqHandler()` that is not part of the contract. It is not virtual, so the BSP calls it on the concrete class, such as `ARNG`. It is needed only when the BSP wires the generator interrupt line. The handler latches a seed or clock error, so that the next `Read()` returns `invalidData`, and it clears the error flags. It does not handle data-ready.

## Deinitialization

`Deinitialization()` on F4, G0 and G4 runs the before-hook first. A non-`ok` status is returned with nothing changed. It then calls `LL_RNG_DeInit()`, which resets the generator. The port comments name the reset bit: the RNG's own AHB2 bit on F4 and G4, and the RNG's own AHB1 bit on G0. If the reset is refused, the call returns `error`. The state and the after-hook stay as they were. On success the port clears the initialized flag and the error latch, sets the state to `deinitialized`, and runs the after-hook.

Nothing is running that the call must end. The port never enables the interrupt, and `Read()` returns before the call does.

The clock of the generator, its kernel clock and its NVIC line stay with the BSP, in `afterPeripheryDeinitialization`. The destructor calls `Deinitialization()` only for an initialized adapter.

After a successful `Deinitialization()`, `Read()` returns `noInit` until the next successful `SetParameters()`. `Fill()` returns `noInit` without a read.

## BSP Duties

The adapter never configures the RCC clock tree or the NVIC. The BSP does these:

- Select a 48 MHz kernel clock for the generator. On F4 this is PLL48CK. On G0 it is HSI48. On G4 it is HSI48 or PLLQ. A wrong clock is reported as a clock error, never as a weak value.
- Enable the bus clock of the generator. `SetParameters()` returns `notReady` while it is off. On F4 the bit is in AHB2, or in AHB1 on F410. On G0 it is in AHB1. On G4 it is in AHB2.
- Leave the generator interrupt unwired, or forward it to `IrqHandler()`. On G0 the line is shared with AES (`AES_RNG_IRQn`).

## Ports

| Family | Class | Port page |
|--------|-------|-----------|
| STM32 F4 | `RNGAdapterF4` | No port page yet |
| STM32 G0 | `RNGAdapterG0` | No port page yet |
| STM32 G4 | `RNGAdapterG4` | No port page yet |
| ESP32, nRF | None in this tree | None |

The F4 port compiles to nothing on parts without the generator, and the F411 has none. The F4 generator is present on the F405, F407, F410, F412, F413, F415, F417, F423, F427, F429, F437, F439, F469 and F479. On G0 the generator is present on the G041, G061, G081 and G0C1. The G0B1 and G071 have none, and the port compiles to nothing there.

The contract header names the ESP32 and the nRF generators as targets. No port of them exists in this tree.
