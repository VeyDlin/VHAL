# STM32F1 demo (STM32F103C8, Blue Pill)

A bring-up demo for the STM32F103C8 on a Blue Pill board (64 KB flash, 20 KB SRAM) on VHAL. It starts the 72 MHz clock from the
8 MHz crystal, runs a command line on USART1, and blinks the LED on PC13. It is the first example for the F1 port, and it needs
nothing but the board and a USB-to-serial adapter: the console is the USART.

## Wiring the demo uses

| Signal | Pin | Notes |
|--------|-----|-------|
| Console TX | PA9 | USART1 transmit, push-pull, to the adapter's RX |
| Console RX | PA10 | USART1 receive, input with pull-up, to the adapter's TX |
| Ground | GND | Share the ground with the adapter |
| LED | PC13 | The board's LED. It lights at a low level |
| Debug | SWD (SWDIO, SWCLK) | For flashing and for the SWD reads of `BSP::failedStep` |

The console runs at 115200 baud, 8 data bits, no parity, 1 stop bit, with no flow control.

## Clocks

| Item | Value |
|------|-------|
| HSE | 8 MHz |
| PLL | x9, from HSE |
| SYSCLK | 72 MHz |
| APB1 / APB2 | 36 MHz / 72 MHz |
| Flash latency | 2 wait states, with prefetch |
| SysTick | 1 kHz; feeds the uptime |

If HSE or the PLL does not start, `BSP::Init()` returns `notReady` and `BSP::failedStep` names the step (1 HSE, 2 PLL,
3 system clock switch, 4 flash latency, 5 console start, 6 console receive). The board then stops in its main loop, with no console.

## The console

The console is the library's command line (`Common/Utilities/CommandLine`). Each line that ends with CR, LF or CR LF is answered, and
a prompt follows each answer. `help` is the library's Help module: it lists the commands from their declarations. The main loop
never waits for a character: the receive interrupt stores each byte, and the loop moves the bytes into the command line.

| Command | Answer |
|---------|--------|
| `help` | The command list |
| `led on` | Lights the LED and keeps it lit |
| `led off` | Turns the LED off and keeps it off |
| `led blink` | Blinks the LED at 1 Hz (the start state) |
| `uptime` | Milliseconds since start |
| `id` | The device ID (the DBGMCU ID field) and the 96-bit unique ID in hex |

Each `led` command is held until the next one. Received bytes that the input ring cannot store are counted in
`BSP::consoleInputDropped`.

On start the console shows the library's banner, then the prompt:

```text
VHAL command line
>
```

Errors are the library's standard texts, for example `hello` gives `unknown command 'hello', try help`.

## Build

Run from this folder. The toolchain is `arm-none-eabi-gcc` on the PATH (the demo was built with GCC 15.2):

```sh
cmake --preset Release -B build/Release
cmake --build build/Release -j 2
```

The outputs in `build/Release/` are `UartConsoleF103.elf` and `UartConsoleF103.bin`. The Debug preset builds into `build/Debug/` the
same way. The linker warnings about `_close`, `_read` and the other unimplemented system calls come from the newlib stubs of
`nosys.specs`; the demo's own sources build without warnings.

## Flash

With an ST-Link on the SWD pins (SWDIO, SWCLK, GND, 3.3 V):

```sh
openocd -f interface/stlink.cfg -f target/stm32f1x.cfg -c "program build/Release/UartConsoleF103.elf verify reset exit"
```

or with `st-flash` from the stlink tools:

```sh
st-flash --reset write build/Release/UartConsoleF103.bin 0x08000000
```

With no programmer, the built-in serial bootloader can load the `.bin` over the same USART1 pins (PA9 and PA10). Set BOOT0 high
and BOOT1 low, reset the board, then run:

```sh
stm32flash -w build/Release/UartConsoleF103.bin -v -g 0x0 /dev/ttyUSB0
```

Set BOOT0 back to low and reset the board to run the demo. The serial bootloader route is not tested on hardware in this repository
yet; the ST-Link route is the one to use first.

## Files

- `CMakeLists.txt`, `CMakePresets.json`, `arm-none-eabi.cmake`: the build, the presets `Debug`, `Release`, `RelSpeed`, `RelDebug`.
- `STM32F103C8_FLASH.ld`: the linker script for 64 KB flash and 20 KB SRAM.
- `main.cpp`: calls `Bsp::Init()` and then `Application::Init()`. Nothing else.
- `BSP/`: the clocks, the LED, the console pins and interrupts, and the unique ID. `Bsp/Irq/` has the SysTick and USART1 handlers.
- `Application/Application.h/.cpp`: starts the demo. It reads `BSP::GetInitStatus()` and stops when the BSP did not start, then runs `DemoUartConsole::Run()`.
- `Application/DemoUartConsole/`: the command line with its commands. `Console/UartPrint.h` is the print over USART1.
