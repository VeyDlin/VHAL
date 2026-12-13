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

## VUB PSRAM build

A third target, `VubPsramF411`, runs the VUB requests over a vendor bulk interface with the PSRAM behind the transfers. The device is a
composite: the CDC-ACM console (with `led`, `key`, `uptime`, `id`, and `psram`, which prints the PSRAM's init status and capacity) and a
vendor bulk interface with WinUSB (MS OS 2.0 descriptor). The bulk interface runs one VUB stack: the requests layer directly over a
two-byte length prefix, with no delivery layer, since USB bulk is reliable and the requests layer's transfers have their own credit, gap
asks and CRC. Its Upload writes the received parts into the PSRAM from offset 0, up to the part's capacity, and its Download reads the same
range back. The other commands of the set have no handler, so the layer refuses them. The stack carries 2056-byte payloads with 2048-byte
parts (`BulkPayloadBytes` and `BulkTransferPartBytes` in `Common/Protocols/Vub/.tool/common/ActuatorCommands.h`): a frame spans many
64-byte USB packets, the vendor function has 4 KB transmit and receive rings with 16-packet IN transfers, and the PC's bulk link takes
frames up to 2056 bytes.

The PSRAM pins are the same as in the PSRAM test build. The bulk interface uses the OTG FS pins of the demo above.

| Endpoint | Address | Notes |
|----------|---------|-------|
| CDC notification IN | 0x81 | The console's notification |
| CDC bulk IN | 0x82 | The console's data in |
| CDC bulk OUT | 0x03 | The console's data out |
| Vendor bulk IN | 0x83 | The transfers' data in, 64-byte packets |
| Vendor bulk OUT | 0x02 | The transfers' data out, 64-byte packets |

The STM32F411 has three endpoint numbers beside endpoint 0. The CDC endpoints take numbers 1 to 3, and the vendor endpoints reuse
numbers 2 and 3 in the direction the CDC endpoints do not use. The device's product ID is `1209:0009` (a test value for this demo
only), and its interface GUID is the one `Common/Protocols/Usb/.tool/common/DemoProducts.h` names for it.

The device has no RNG, so the requests layer's session comes from the unique ID and the cycle counter. The PC picks its session from the
clock on every vubcheck run, so each run starts with a value different from the last.

Build (the same preset as the demo above):

```sh
cmake --preset RelSpeed -B build/RelSpeed
cmake --build build/RelSpeed --target VubPsramF411 -j 2
```

The output is `build/RelSpeed/VubPsramF411.elf`, with the `.bin` and `.hex` beside it. The RelSpeed image has 113,028 bytes of text, 52
bytes of data and 30,880 bytes of bss, and it ends at 0x0801B9B8, which is below 0x08020000 (sectors 0 to 4). Sectors 5 to 7 stay unused.

The PSRAM storage sets the CE# low maximum to 8 us, the bound of the ESP-PSRAM64H this board carries. A board whose part is the 105 C
grade of the APS6404L (3 us) must drop that line and keep the driver's default.

Flash it with the same ST-Link command, naming that file:

```sh
openocd -f interface/stlink.cfg -f target/stm32f4x.cfg -c "program build/RelSpeed/VubPsramF411.elf verify reset exit"
```

Run the round trip from the PC, with vubcheck built as its README says. Upload first, then download the same size. Each run checks its
own result, and the download compares every byte with the pattern, so a byte the PSRAM lost or mixed up fails the run. The PSRAM keeps
its data while the board is powered, so the two runs can be separate runs on one powered board:

```sh
vubcheck --link bulk --target f411 --upload 65536 --timeout 600
vubcheck --link bulk --target f411 --download 65536 --timeout 600
```

Each run prints one line with the bytes, the seconds, the rate in bytes per second for its direction, the frames the PC dropped, and the
result (PASS or FAIL). Add `--loss 3` to either run to drop every third outgoing frame on the PC side, so the resends are exercised too.
The measured runs are in the board check's wiki page (`.wiki/Common/Protocols/Vub/.tool/board/Readme.md`, Results).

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
- `main.cpp`: calls `Bsp::Init()` and then `Application::Init()`. Nothing else.
- `Application/Application.h/.cpp`: starts the demo. It reads `BSP::GetInitStatus()`, stops when the clock did not start, then runs `DemoVubPsram::Run()` for `VHAL_DEMO_VUB_PSRAM` and `DemoUsbCdc::Run()` otherwise.
- `BSP/`: the clocks, the pins, the interrupts, the unique ID, the LED and the key. `Bsp/Irq/` has the SysTick and OTG FS handlers.
- `Application/DemoUsbCdc/`: the console. `Descriptors/CdcDescriptors.h` has the device and configuration descriptors and
  their compile-time checks. `Console/CdcPrint.h` is the print over the port, with the TX ring size and its reason.
- `Application/DemoPsram/`: the `psram` command and its SPI1 setup, built only into `USBCdcPsramF411`.
- `Application/DemoVubPsram/`: the composite console and vendor bulk device, the VUB stack and the PSRAM storage, built only into
  `VubPsramF411`. `Descriptors/VubPsramF411Descriptors.h` has the descriptors and their compile-time checks, `Storage/PsramStorage.cpp`
  the SPI1 and PSRAM setup, and `Clock/WrappingClock.h` the microsecond clock of the stack.
