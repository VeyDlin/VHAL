# STM32F4 demo (STM32F411)

A bring-up demo for the STM32F411 (512 KB flash, 128 KB SRAM) on VHAL. It starts the 96 MHz clock from the 25 MHz crystal, runs
the USB OTG FS device port, and presents one CDC-ACM serial port as a console. It is the first example for the F4 port, and
it needs no UART: the console is the USB serial port.

The device enumerates as pid.codes `1209:0008` (`USB Console`, `VHAL`). The ID is a test value for this demo only.

## Wiring the demo uses

| Signal | Pin | Notes |
|--------|-----|-------|
| USB D- / D+ | PA11 / PA12 | Alternate function 10 (OTG FS), very high speed, no pull |
| LED | PC13 | Push-pull; lit by a low level |
| Key | PA0 | Pull-up on; the key pulls the pin to ground when pressed |
| Debug | SWD | For the flash and the SWD reads of `BSP::failedStep` |

## Clocks

| Item | Value |
|------|-------|
| HSE | 25 MHz |
| PLL | M 25, N 192, P 2, Q 4 |
| SYSCLK | 96 MHz |
| USB | 48 MHz (PLL Q output) |
| APB1 / APB2 | 48 MHz / 96 MHz |
| Flash latency | 3 wait states, with prefetch and both caches |
| SysTick | 1 kHz; calls the USB port's `TickHandler()` |

If HSE or the PLL does not start, `BSP::Init()` returns `notReady` and `BSP::failedStep` names the step (1 HSE, 2 PLL, 3 system
clock switch, 4 flash latency). The board then stops in its main loop, with no USB.

## The console

The device is a CDC-ACM serial port. The line coding the host sets is accepted and not used, because the data moves at USB speed.
The console is the library's command line (`Common/Utilities/CommandLine`). Each line that ends with CR, LF or CR LF is echoed and then
answered, and a prompt follows each answer. `help` is the library's Help module: it lists the commands from their declarations.
The main loop never waits for the host. Text the transmit ring cannot take is dropped and counted (`CdcPrint::GetDropped()`).

| Command | Answer |
|---------|--------|
| `help` | The command list |
| `led on` | Lights the LED while the port is open |
| `led off` | Turns the LED off while the port is open |
| `key` | `key pressed` or `key released` |
| `uptime` | Milliseconds since start |
| `id` | The device ID (the chip's DBGMCU ID, `0x431` for the F411) and the 96-bit unique ID in hex |

While no terminal is open (DTR low) the LED blinks at 1 Hz. When the host opens the port, the console prints its banner and the
LED follows the `led` command.

On connection the terminal shows the library's banner, and the prompt follows it:

```text
VHAL command line
>
```

Errors are the library's standard texts: `hello` gives `unknown command 'hello', try help`, a bare `led` lists the LED group as
`help led` does, `key extra` gives `key: too many arguments`, and input the ring could not hold is reported as `input lost`.

Input limits, as measured on the host with the console's own declarations:

- The parser keeps no line, so a command line has no length limit of its own.
- The input ring holds 128 bytes between two main loop passes (`InputRing<128>`). The main loop reads at most 64 bytes per pass, the
  size of one bulk packet, so a host write is never lost while the console runs its lines.
- The Help module keeps a 64-character copy of the line (`Help`), and this set's longest help line is shorter than that. A longer line
  that starts with `help` is refused as `input lost`, not read as an unknown command. A set with a longer help line lists a
  `HelpModule<N>` with a copy of N characters, and the default `Help` refuses it at compile time.

Then, for example:

```text
help
  led     (group) the LED: led on, led off
  key     prints the key state
  uptime  prints the milliseconds since start
  id      prints the device ID and the unique ID
key
key released
```

## PSRAM test build

A second target, `USBCdcPsramF411`, adds the `psram` console command and the SPI1 pins. The default target above does not compile
that code, and its command set is unchanged.

| Signal | Pin | Notes |
|--------|-----|-------|
| PSRAM CS | PA4 | GPIO output, software chip select |
| PSRAM SCK | PA5 | SPI1, AF5 |
| PSRAM MISO | PA6 | SPI1, AF5 |
| PSRAM MOSI | PA7 | SPI1, AF5 |

The data runs at 48 MHz (APB2 96 MHz / 2). Each Read ID carries the PSRAM's 33 MHz limit, so the bus lowers the clock to 24 MHz (/4)
for it and restores 48 MHz after. The command first prints the clock, the SPI1 CR1 and SR registers, and two direct `9Fh` ID reads
(one with the 33 MHz limit, and one at 6 MHz, prescaler /16); it then prints Init's
status and, on a failure, the raw bytes Init read. Each step prints its status and the command continues after a failure, so one
run shows the raw reads, Init's status and the pattern. On success it prints the ID, the capacity and the full EID (a separate
Identify at 8 us), writes and reads a 4 KiB pattern at `0x3F0` across the 1 KiB page edges and 256 bytes at `0x7FFF00`, and prints
PASS or FAIL with the first mismatch. The Init ID window and the pattern use the default 3 us CE# bound. The PSRAM build's console
transmit ring is 512 bytes, so this diagnostic reply fits.

Build:

```sh
cmake --preset RelSpeed -B build/RelSpeed
cmake --build build/RelSpeed --target USBCdcPsramF411 -j 2
```

The output is `build/RelSpeed/USBCdcPsramF411.elf`, with 89,252 bytes of flash and 12,456 bytes of RAM in the RelSpeed build. Flash
it with the same ST-Link command, naming that file:

```sh
openocd -f interface/stlink.cfg -f target/stm32f4x.cfg -c "program build/RelSpeed/USBCdcPsramF411.elf verify reset exit"
```

## Build

Both presets build with `arm-none-eabi-g++`. Run from this folder:

```sh
cmake --preset RelSpeed -B build/RelSpeed
cmake --build build/RelSpeed -j 2
```

The outputs in `build/RelSpeed/` are `USBCdcF411.elf`, `USBCdcF411.hex` and `USBCdcF411.bin`. The Debug preset builds into
`build/Debug/` the same way. The linker warnings about `_close`, `_read` and the other unimplemented system calls come from the
newlib stubs of `nosys.specs`; the demo's own sources build without warnings.

## Flash

With an ST-Link on the SWD pins:

```sh
openocd -f interface/stlink.cfg -f target/stm32f4x.cfg -c "program build/RelSpeed/USBCdcF411.elf verify reset exit"
```

## Files

- `CMakeLists.txt`, `CMakePresets.json`, `arm-none-eabi.cmake`: the build, the presets `Debug`, `Release`, `RelSpeed`, `RelDebug`.
- `STM32F411XE_FLASH.ld`: the linker script for 512 KB flash and 128 KB SRAM.
- `main.cpp`: calls `BSP::Init()` and then `DemoUSBCdc::Run()`.
- `BSP/`: the clocks, the pins, the interrupts, the unique ID, the LED and the key. `BSP/IRQ/` has the SysTick and OTG FS handlers.
- `Application/DemoUSBCdc/`: the console. `Descriptors/CdcDescriptors.h` has the device and configuration descriptors and
  their compile-time checks. `Console/CdcPrint.h` is the print over the port, with the TX ring size and its reason.
- `Application/DemoPsram/`: the `psram` command and its SPI1 setup, built only into `USBCdcPsramF411`.
