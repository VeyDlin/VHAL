# NRF52840 demo: SPI NOR over SPIM3

A bring-up demo for the nRF52840 (1 MB flash, 256 KB RAM). It prints over an RTT channel and runs VHAL's SPI NOR driver on an external W25Q128JV flash, on SPIM3. The test runs once at start, and the board then idles, so the RTT channel keeps its text for the host to read.

## Image placement

The image is linked for the application region only:

| Region | Range | Use |
|--------|-------|-----|
| Flash | `0x26000` to `0xED000` | The image: vector table first at `0x26000` |
| RAM | `0x20000008` to `0x20040000` | The image's data, bss, stack (8 KB) |

The chip below `0x26000` (the MBR, and the bootloader or SoftDevice) and the range from `0xED000` to `0x100000` are not touched. The linker script is `NRF52840_APP.ld`. `VTOR` is moved to the image's vector table at start.

## Wiring

| Signal | Pin (port * 32 + pin) | Notes |
|--------|-----------------------|-------|
| Flash chip select (CSN) | 2 (P0.02) | GPIO, driven in software by the SPI adapter (not the hardware CSN pin) |
| SCK | 47 (P1.15) | SPIM3 |
| MOSI | 43 (P1.11) | SPIM3 |
| MISO | 45 (P1.13) | SPIM3 |
| Flash rail enable | 13 (P0.13) | Output, set high before the flash is used; 10 ms settle |

The SPI clock is 8 MHz. The NOR test reads the flash over this clock.

## The console

The console is RTT channel 0 (`Common/Protocols/Rtt`, up buffer 1024 bytes, down buffer 64 bytes). The control block is in the image's RAM and is found by its id text `SEGGER RTT`. The host reads it with a SEGGER-compatible RTT client. A full up buffer trims a write: the text that does not fit is dropped, and the rest of the test keeps running.

The printed lines:

| Line | Meaning |
|------|---------|
| `nRF52840 NOR test` | Banner |
| `FICR part ... variant ... device id ...` | The chip's FICR identity |
| `spi clock ... Hz` | The clock the SPI adapter installed |
| `1 JEDEC ID` | The result of 9Fh; `EF 40 18` is the W25Q128JV |
| `2 SFDP` | The parsed geometry and the part's maxima |
| `3 unique ID`, `3 status 1`, `3 status 2` | 4Bh and the status registers 05h and 35h |
| `4 erase 4 KB` | The sector erase at `0xFFF000`, with its time |
| `5 blank read back` | The count of bytes not `0xFF` after the erase (expected 0) |
| `6 program ...`, `6 read back and compare` | The counter pattern, page by page, and the compare |
| `7 erase 64 KB`, `7 blank check` | The block erase at `0xFF0000` and the blank check |
| `8 read 1 MB` | A 1 MB read from `0x0`, with the time and the rate in Mbit/s |
| `done` | The end of the test |

A failed step prints its status and the test stops with `sector test failed` or `block test failed`.

## Erase and program limits

The test erases and programs only the top 64 KB of the flash (`0xFF0000` to `0xFFFFFF`). Any erase or program outside that range is refused by the test. This is the one area the demo may change.

## Not verified

- The 4Bh (unique ID) command is not in the repository's flash documentation. Its answer is printed as read, and it must be checked against the part's datasheet.
- SR3 (15h) is not read: the repository does not list it.
- The SPIM3 errata are not handled (see the SPI adapter page).

## USB network build (TCP/IP over CDC-NCM, FreeRTOS)

The target `NRF52840UsbNetwork` makes the board a network adapter for the PC, with the same device, services and addresses as the STM32F411
demo: one CDC-NCM function, `192.168.7.1/24` with a DHCP lease from `192.168.7.100` and no router and no DNS server in it, HTTP on port 80
(`/`, `/status`, `/bytes?count=N`), echo on 7, discard on 9 and characters on 19. The commands for the PC are in the F411 demo's Readme. The
product ID is `1209:000D` (a test value for this demo only). The code is in `.demo/Shared/UsbNetwork/`; this folder gives the board's part.

**Pins.** The image drives no pin but the USB connector's. It has no flash and no rail: `VHAL_USB_NETWORK` leaves out the flash and rail
objects of the BSP, so P0.02, P1.11, P1.13, P1.15, P0.13, P0.18, P0.09 and P0.10 are not touched, and the SPI driver is not in the image.

**UICR.** Unchanged. `ENABLE_APPROTECT`, `CONFIG_GPIO_AS_PINRESET` and `CONFIG_NFCT_PINS_AS_GPIOS` are not defined by any target. The
`.hex` of the build has its lowest record at `0x26000`, its end at `0x38008`, and no record at or above `0x10000000`.

**Interrupts and the kernel.** The nRF52840 has three priority bits (`__NVIC_PRIO_BITS` 3 in the MDK), so level n is the byte `n << 5`:

| Vector | Level | Why |
|--------|------:|-----|
| USBD (`USBD_IRQHandler`) | 6 | Its handler signals the runner's thread through `xTaskNotifyFromISR`, so it must not be more urgent than the syscall level 5 |
| POWER_CLOCK (`CLOCK_POWER_IRQHandler`, the MDK's name of the vector) | 6 | The USB supply events (USBDETECTED, USBPWRRDY, USBREMOVED). Same level as USBD, so neither preempts the other and the POWER handler may call the FromISR functions too |
| Syscall maximum (`configMAX_SYSCALL_INTERRUPT_PRIORITY`) | 5 | The port asserts it is not zero; the USB level is below it in urgency |
| Kernel (SysTick and PendSV) | 7 | The port sets both to the lowest level at the scheduler's start, with an OR into the priority register |

Without FreeRTOS the USB level is 2 and POWER_CLOCK 3, as the USB bench and the ring store download have them. The BSP sets the levels in
`InitUsb()`, which `Application::Init()` calls before `DemoUsbNetwork::Run()`. The ring store download calls it in its own `Run()`.

The tick: `SysTick_Handler` (`Periphery/Adapter/Port/Nordic/System.cpp`) calls the VHAL tick and, with FreeRTOS, `OS::Rtos::HandleSysTickInterrupt()`.
The first stack pointer is read from the vector table at `VTOR`, which `System::InitPlatform()` sets to `0x26000` before the scheduler starts. The
SVC and PendSV entries of the table are the kernel's handlers through `vPortSVCHandler` and `xPortPendSVHandler`, mapped in
`Config/FreeRTOSConfig.h` to the MDK's `SVC_Handler` and `PendSV_Handler`. `configPRIO_BITS` is 3, the lowest level 7.

**Random source.** The RNG of the chip (`RngAdapterNRF52`, with the bias correction on). It starts at the first word, which is the first
TCP connection's. A word that does not come within the adapter's 10 ms timeout stops the board with the text "RNG gave no word" through
`System::Abort`, rather than giving a weak or repeated number. `/status` gives `entropySamples: null`, since there is no seed to count.

**Unique ID.** Twelve bytes: the FICR's `DEVICEID[0]`, `DEVICEID[1]` and `DEVICEADDR[0]`, least significant byte first. The MACs and the
serial number come from them as on the F411. The product sheet is not in the repository, so the uniqueness of `DEVICEADDR` is not checked
here.

**Sizes** (`arm-none-eabi-gcc` 15.2, MinSizeRel, the `NRF52840UsbNetwork.elf` of the build; `arm-none-eabi-size -A`):

| Part | Size | Share |
|------|-----:|------:|
| text | 68,564 B | 8.4 % of the 815,104 B of application flash (`0x26000` to `0xED000`) |
| data | 1,240 B | |
| bss | 110,904 B | |
| data and bss together | 112,144 B | 42.8 % of 256 KB |
| main stack (MDK `__STACK_SIZE`) | 8,192 B | 3.1 % of RAM |

The other nRF targets are unchanged to the byte by this change. The per-part breakdown is in the map file, `build/MinSizeRel/NRF52840UsbNetwork.map`.

**Buffers and rates.** The TCP rings are 4096 bytes each way for five connections (40 KB). The NCM queues take an NTB of 4096 bytes each way,
which is 64 full-speed packets, so one transfer carries about two full frames and the per-transfer cost is paid half as often as with 2048;
eight frames each way let the next NTB wait while one is in flight. The IN side uses the PPI chain on channel 0, as the ring store
download does. The services write whole segments (`StreamBufferBytes`, two of them, and `HttpWriteBufferBytes`, one).

Measured on the board with a Windows 11 PC, the MinSizeRel build, each figure over 5 to 6 seconds and every byte checked where it comes back:

| What | Rate or time |
|------|-------------:|
| PC to board (discard) | 2.4 Mbit/s |
| Board to PC (characters) | 3.5 Mbit/s |
| Echo, each way at the same time | 2.3 Mbit/s |
| HTTP, `/bytes` of 1,000,000 bytes | 2.5 to 2.9 Mbit/s |
| Echo of 1 byte | median 1.5 ms, 99 % within 6.7 ms |
| Echo of 1000 bytes | median 7.1 ms, 99 % within 9.9 ms |

The core is about 95 % busy at these rates, and about 40 % of its time is the interrupt of the USB driver. An `-O2` build gives 5 to 25 % more.

**Status line.** Once a second, over RTT (channel 0, 1 KB up): one line `status ms ... rx ... tx ... dropRx ... dropTx ... stackFrames ...
stackMalformed ... stack tcpip <bytes> web <bytes> echo <bytes> discard <bytes> characters <bytes> status <bytes>`. The stack figures are the
unused stack of each thread in bytes, `-` where the port gives none. The status thread runs at `belowNormal`, and it is not in its own list.

**Stacks.** The thread depths are the F411's, in words: 512 for the runner, 640 for the web thread, 384 for each stream service, 256 for the
status thread. After 20 minutes of all services at once the web thread had used 1,604 bytes, the runner 1,248 and a stream service 740.

**Build.** From this folder:

```sh
cmake --preset MinSizeRel -B build/MinSizeRel
cmake --build build/MinSizeRel --target NRF52840UsbNetwork -j 2
```

The outputs are `NRF52840UsbNetwork.elf`, `.hex` and `.bin` in `build/MinSizeRel/`.

**Files.** In `Application/DemoUsbNetwork/`: `Board.h/.cpp` the board's class (the USB device, the unique ID, the RNG, the clock, the
constants, the start of FreeRTOS); `Config/` the target's `VHALConfig.h` and `FreeRTOSConfig.h`; `Kernel/KernelHooks.cpp` the assert, the
stack overflow hook and the idle and timer memory; `Status/StatusThread.h/.cpp` the status line. In `Bsp/`, `VHAL_USB_NETWORK` keeps the
flash and the rail out, and `VHAL_RTOS_FREERTOS` gives the USB levels above.

**Checked on the board** (Windows 11): the enumeration without a driver; the lease `192.168.7.100`, with the PC's default route unchanged; `ping`
under 1 ms; every service; 20 minutes of all of them at once with 13,566 HTTP answers and 145 connections, every echoed byte right and no frame
dropped; a restart of the board, after which the PC reaches it again in about 1.5 seconds.

**Not checked:** a replug of the cable (the POWER_CLOCK path, which the image needs for USBREMOVED), the PC's sleep and wake, and Linux or macOS.
