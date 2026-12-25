# VUB over vendor bulk with a microSD card (ESP32-P4)

This demo runs the VUB transfers over the vendor bulk interface of an ESP32-P4 (WinUSB), with a microSD card behind them. `Upload` writes
the bytes the PC sends into the card from byte 0. `Download` reads the same range back to the PC. The card is a test card: the first N
bytes of it are overwritten by an upload of N bytes. With the default option `CONFIG_VHAL_DEMO_RAW_PSRAM`, the raw transfers use a PSRAM
buffer and do not touch the card; see [The raw transfers](#the-raw-transfers).

The demo is a sibling of `.demo/STM32F4` (`VubPsramF411`, the same transfers over a PSRAM) and uses the same VUB stack, with the
requests layer directly over a two-byte length prefix, with no delivery layer. The parts are 2048 bytes (payloads of 2056), and the vendor
function has 4 KB rings, as the F411 demo has.

With the option off, the card is not read or written one part at a time. A download's source is a `Vub::ReadAheadSource` over the card, and a file `get` reads
through one too; an upload's sink is a `Vub::WriteBehindSink` over the card. Each one stages the parts in a 64 KB buffer of internal memory,
aligned to the 64-byte cache line (`TransferStageBytes`, `CacheLineBytes` in `Application/DemoVubSd/DemoVubSd.cpp`). The SDMMC adapter
moves a buffer that is DMA-capable and aligned without its one-block bounce buffer, so the card sees one read or write of up to 64 KB where
the parts were 2 KB. The layer runs one read and one write at a time, so there are two buffers, `readStage` and `writeStage`.

Reference: `.demo/ESP32/` for the project layout, and `.demo/STM32F4/Application/DemoVubPsram/` for the transfers.


## Requirements

| Tool | Purpose |
|---|---|
| **ESP-IDF** 5.5 | Toolchain, build system, FreeRTOS |


## Build

```sh
cd .demo/ESP32P4
idf.py build
```

The target comes from `sdkconfig.defaults` (`CONFIG_IDF_TARGET="esp32p4"`). `sdkconfig.defaults` also selects the USB Serial/JTAG console, a
1000 Hz FreeRTOS tick, no exceptions and no RTTI, and a 16 MB flash. It also turns the PSRAM on (`CONFIG_SPIRAM`) and keeps `malloc` in
internal memory (`CONFIG_SPIRAM_USE_CAPS_ALLOC`).

ESP-IDF reads `sdkconfig.defaults` only when it creates `sdkconfig`. A build tree made before a change to the defaults keeps its old
`sdkconfig`, so delete that file (it is generated and not in git) after pulling a change to `sdkconfig.defaults`. Without that, an old tree
builds without the PSRAM, and the console does not print the `raw psram buffer` line at start.

The USB adapter is `AusbBufferDma` (`Bsp/Bsp.h`): the OTG core moves the packets by buffer DMA, and the CPU does not copy them through the
FIFOs. That family needs the ESP-IDF component `esp_mm` in `REQUIRES` (`main/CMakeLists.txt`). The bulk channel's stages are aligned to the
64-byte cache line, so the adapter hands them to the core without copying them.

Inside the VHAL repository the demo uses the enclosing checkout. Elsewhere, pass the checkout: `idf.py -D VHAL_DIR=/path/to/VHAL build`.


## Flash

```sh
idf.py -p PORT flash
```

`PORT` is the COM port of the USB Serial/JTAG console, which is the FS Type-C connector (see below).


## The two cables

| Connector | Speed | What it carries |
|-----------|-------|-----------------|
| FS Type-C | full speed | The console (ESP-IDF's USB Serial/JTAG) and flashing. The demo prints its status here with `printf` |
| HS Type-C | high speed (480 Mbit/s) on a high-speed host, full speed (12 Mbit/s) on a full-speed host or hub | The vendor bulk interface that carries the VUB transfers. The device enumerates at the fastest speed the host and the hub allow |

The board has no USB-UART bridge, so the FS Type-C is the only console and the only way to flash.


## The raw transfers

The raw `upload` and `download` have two homes, chosen by `CONFIG_VHAL_DEMO_RAW_PSRAM`. The option is set in menuconfig as "Raw upload and
download use a PSRAM buffer", it needs `SPIRAM`, and it is on by default:

| Transfer | With the option | Without the option |
|----------|-----------------|--------------------|
| raw `upload` | the PSRAM buffer | the card, through a write-behind wrapper |
| raw `download` | the PSRAM buffer | the card, through a read-ahead wrapper |
| `list` and `get` | the card | the card |

With the option, `Run()` allocates the buffer with `heap_caps_malloc(MALLOC_CAP_SPIRAM)` before it probes the card. Its size is 16 MiB, the
largest transfer the PC tool sends, or the largest free PSRAM block when that is smaller; the console prints the size. A failed allocation
refuses the raw transfers, as the card does while it is not ready. An upload leaves the card alone, so the volume stays mounted and is not
released.

The PSRAM is mapped through the cache, so the buffer is plain memory: the layer reads and writes it through a `MappedMemory` over the span
(`Common/Drivers/Memory/RandomAccess/MappedMemory.h`), with no driver. `sdkconfig.defaults` sets `CONFIG_SPIRAM=y` and
`CONFIG_SPIRAM_USE_CAPS_ALLOC=y`, so an ordinary `malloc` stays in internal memory and only the explicit request takes the PSRAM.

The buffer is not the card. A reset loses it, so a download after a reset returns whatever the buffer then holds. `list` and `get` always
read the card.


## The microSD card

| Item | Value |
|------|-------|
| Slot | slot 0, 4-bit |
| Pins | the slot's IOMUX pins: CLK 43, CMD 44, D0 39, D1 40, D2 41, D3 42 |
| Clock | 40 MHz (`CardFrequencyKhz` in `Storage/SdStorage.cpp`) |
| Supply | on-chip LDO channel 4, at 3300 mV, through ESP-IDF's `sd_pwr_ctrl_new_on_chip_ldo()` |

Before the card is probed, its supply is switched off for one second (`CardPowerOffMs` in `Storage/SdStorage.cpp`). On the board this
demo was run on, the card's VDD is the LDO channel's output with no other switch, and a reset of the chip does not take it away. A card left
in SPI mode by an earlier program (a CMD0 with DAT3 low) answers no SD-mode command until its supply goes off; without the power cycle it
timed out on its first ACMD41 after every reset.

The card is probed once at start. The console prints the init status, the card's capacity in blocks, and the USB start status. A card that
does not answer shows as a non-zero status, and the transfers are refused until a restart.

The card is read through a read-ahead wrapper, `PrefetchBlockDevice` from `Common/Drivers/Memory/BlockDevice`. After a read of at least 32 KB,
the wrapper asks a prefetch thread to read the next range of the same length, up to a 64 KB window, while the transfer sends the data it
has. The window is a 64-byte aligned array in `Storage/SdStorage.cpp`, and both the raw byte view and the FAT volume read through it. A write
that overlaps the window drops it, so the next read sees the new bytes.

The console is the chip's USB Serial/JTAG, and what the chip prints while no program on the PC has the port open is lost. To see the start
lines, open the port first and reset the chip from it, as `idf.py -p <port> monitor` does.


## The file service

The card's volume is served by a file service (`Vub::FileService`, see `.wiki/Common/Protocols/Vub/Files/FileService.md`) with two
commands of the vendor bulk interface:

| Command | Request | Reply |
|---------|---------|-------|
| `list` (0x1A) | a path of the volume, for example `/` or `/SUB` | the listing of the directory, as a download |
| `get` (0x1B) | a path of a file, for example `/SUB/GAMMA.BIN` | the bytes of the file, as a download |

The volume is mounted by the first `list` or `get`: a FAT module, read-only (`Writable` is false in the build), on the whole card. The card
has no partition table, so the FAT boot sector is at byte 0 (a superfloppy image). A mount that fails answers `noVolume`, and the next
command tries the mount again.

A raw `upload` writes the card from byte 0, so it destroys the volume. The demo therefore releases the volume before it starts an upload
(the file service closes its sources, and the module unmounts), and the next `list` or `get` mounts it again. While an upload runs, a
`list` or `get` is answered `busy`. A raw `download` reads the card and does not touch the mount.

The statuses of the replies are those of `Vub::FileStatus` (`notFound`, `isDirectory`, `busy`, `noVolume` and the others). The
`list` and `get` commands share the chain's one transfer with the raw transfers: a file transfer that runs makes a raw transfer `busy`,
and the other way round.

The file commands are used by vubcheck: `--list PATH` and `--get PATH --out FILE` (see `.wiki/Common/Protocols/Vub/.tool/board/Readme.md`).


## Putting a volume on the card

The volume is a FAT12, FAT16 or FAT32 image with no partition table, written at byte 0 of the card. On Linux, for example:

```sh
truncate -s 64M volume.img
mkfs.fat -F 16 volume.img
sudo mount -o loop volume.img /mnt/volume
sudo cp some-file.bin /mnt/volume/
sudo umount /mnt/volume
```

Then write the image to the card with vubcheck (the upload writes the image from byte 0 and keeps the rest of the card):

```sh
vubcheck --link bulk --target p4 --upload-file volume.img
```

The image must not be larger than the card. The upload takes the volume away from the file service, so a `list` or `get` issued during
the upload answers `busy`, and the next one mounts the new image.


## The USB device

| Item | Value |
|------|-------|
| Vendor ID | `1209` (pid.codes test value) |
| Product ID | `000A` |
| Interface | 0, vendor bulk with WinUSB (MS OS 2.0 descriptor) |
| Endpoints | bulk IN `0x81`, bulk OUT `0x01`, 512-byte packets at high speed, 64-byte packets at full speed |
| Interface GUID | `{AEFEB9A2-CB91-431F-8803-0EA1A0338E83}` |
| Serial number | the chip's base MAC address, as hex text |

The values are in `Common/Protocols/Usb/.tool/common/DemoProducts.h`, which vubcheck also reads.


## Round trip with vubcheck

Build vubcheck as its own README says, then run an upload and a download of the same size:

```sh
vubcheck --link bulk --target p4 --upload 65536 --timeout 600
vubcheck --link bulk --target p4 --download 65536 --timeout 600
```

The upload writes the N bytes from offset 0 of the card. The download reads the same N bytes back, and the PC compares every byte with the
pattern, so the download is the check of both. Each run prints one summary line with the result (PASS or FAIL). Add `--loss 3` to either
run to drop every third outgoing frame on the PC side, so the resends are exercised too.

With the option off, the card's first N bytes are overwritten by the upload. Use a card whose data may be lost. With the option on, the upload
goes to the PSRAM buffer and the card keeps its data.

With the option off, the card is written in the loop that serves the link. While the card is busy with a write, the loop waits, and nothing on the link is
answered. The longest such wait measured was 95 ms in a 4 MB upload. Some uploads end with `final=12` (a timeout) after all their parts
were sent: 3 of 10 on 2026-12-09, all 64 KB to 1 MB. The cause is not settled yet (#147). The measured runs are in the board-check wiki
(`.wiki/Common/Protocols/Vub/.tool/board/Readme.md`, Results).


## The WebSocket client test

The option "Run the WebSocket client test instead of the VUB demo" (`CONFIG_VHAL_DEMO_WEBSOCKET_CLIENT`, menuconfig) builds
`DemoWebSocketClient` in place of the VUB demo. The ESP32-P4 has no radio: Wi-Fi runs on an ESP32-C6 coprocessor over SDIO, through the
`esp_wifi_remote` and `esp_hosted` components. `main/idf_component.yml` adds them only when the option is on, so the VUB demo builds without
them.

The test joins the access point of the ESP32 WebSocket server demo (`.demo/ESP32/Readme.md`, "WebSocket Server"), then prints one `PASS` or
`FAIL` line per check and a `SUMMARY` line: the Wi-Fi address, `GET /hello`, the WebSocket handshake, text and binary echoes of 1000 and
8000 bytes, ping and pong, two sessions and a broadcast, the round-trip rate of 100 echoes of 4096 bytes, and the close handshake.

The coprocessor's firmware must have the major version of the host's `esp_hosted` (3.x here). A 3.x host starts with a 2.x coprocessor, but
its Wi-Fi does not stay connected, and it cannot update that coprocessor either: the coprocessor refuses its first OTA block. Update a 2.x
coprocessor from a 2.x host with ESP-Hosted's `host_performs_slave_ota` example.

The option also needs a larger app partition and room in PSRAM, so `sdkconfig.defaults` selects the single-app partition table with a 1.5 MB
app (`CONFIG_PARTITION_TABLE_SINGLE_APP_LARGE`) and lets static buffers live in PSRAM (`CONFIG_SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY`).


## USB network build (TCP/IP over CDC-NCM, high speed)

The option `CONFIG_VHAL_DEMO_USB_NETWORK` (menuconfig: "Run the USB network demo instead of the VUB demo") makes the chip a network adapter
for the PC over the high-speed connector. It is the shared demo of `.demo/Shared/UsbNetwork`, the same as on the nRF52840 and the F411: one
CDC-NCM function at high speed, `192.168.7.1/24` with a DHCP lease from `192.168.7.100` and no router and no DNS server in it, HTTP on port 80,
echo on 7, discard on 9 and characters on 19. The product ID is `1209:000E` (a test value for this demo only). The board's part is
`Application/DemoUsbNetwork/Board.h/.cpp`.

Build, from `.demo/ESP32P4` with ESP-IDF 5.5:

```sh
idf.py -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.usb-network" build
```

`sdkconfig.usb-network` sets the option, the optimization for speed, the panic text on the console and the watchpoint at the end of each stack.
The console stays on the USB Serial/JTAG connector (the FS Type-C, as in the rest of this demo). The network is on the HS Type-C.

**Connectors.** The FS connector carries the console and flashing. The HS connector carries the network at 480 Mbit/s when the host is at high
speed. The device enumerates at high speed only on a high-speed port: `Board::HighSpeed` is true, so the descriptors have their high-speed forms
(`HighSpeed()` in `Descriptors/NetworkDescriptors.h`) and the port is asked for `highSpeed`.

**Program start.** `app_main()` calls `Bsp::Init()` and then `DemoUsbNetwork::Run()`, which creates the threads and returns, since ESP-IDF's
scheduler is running already. `Board::StartScheduler()` does nothing. `Application.cpp` is not built with this option: the VUB and WebSocket
demos stay as they were.

**Unique ID.** Twelve bytes, as the shared code reads them: the eFuse MAC (`MAC_FACTORY`, 6 bytes, `esp_efuse_mac_get_default()`), written twice.
The host's MAC and the device's MAC then differ only in the last byte of the device's (`DemoProducts.h` adds 1 when they are equal), and the
serial number repeats the six bytes. The chip's `OPTIONAL_UNIQUE_ID` (`esp_efuse_table.csv`, line 264) is not read.

**Random source.** `esp_random()`. The chip has no radio, so the entropy is the SAR ADC noise, which ESP-IDF keeps enabled after the start on
chips without a radio, and the generator's secondary source (`random.rst` in the ESP-IDF documentation). `/status` gives `entropySamples: null`.

**Stacks and buffers.** The stacks are in words: 1024 for the runner and the web thread, 768 for each stream service. After a load of all services the
runner had used 1,080 bytes, the web thread 1,696 and a stream service 1,104. TCP: 5 connections, rings of 16384 bytes each way, in internal RAM.
NCM: NTBs of 16384 bytes each way and 16 frames each way. The stream buffers and the HTTP write buffer hold 4 segments of 1460 bytes.

**Rates**, measured with a Windows 11 PC, every byte checked where it comes back:

| What | Rate or time |
|------|-------------:|
| PC to board (discard) | 37 to 43 Mbit/s |
| Board to PC (characters) | 61 Mbit/s |
| Echo, each way at the same time | 22 Mbit/s |
| HTTP, `/bytes` of 1,000,000 bytes | 42 to 45 Mbit/s |
| Echo of 1 byte | median 0.4 ms, 99 % within 1.8 ms |
| Echo of 1000 bytes | median 0.8 ms, 99 % within 2.1 ms |

**Buffer DMA.** The NCM buffers are members of the library's `NcmFunction` (`Common/Protocols/Usb/Class/Cdc/NcmFunction.h`), in a static object of
`DemoUsbNetwork.cpp`. The core moves a span without a copy only when it is aligned: an OUT span must start on a 64-byte cache line and be a
multiple of 64 bytes, an IN span must start on a 4-byte word (`SpanQualifiesOut()` and `SpanQualifiesIn()` in
`Periphery/Adapter/Port/ESP32/Common/UsbDwc2ESP.h`). The board part cannot align these buffers: they are the library's members, and an `alignas`
in `Board.h` does not reach them. An `alignas(64)` on the two `std::array` members in `NcmFunction.h` would do it. Its cost is the padding of
at most 63 bytes per member. Without it, each 512-byte packet of the OUT path goes through its bounce slot and a copy. The copy cost is not
measured.

**Sizes** (ESP-IDF 5.5.2, `riscv32-esp-elf` 14.2, the `VHALDemoP4.elf` of the build with `sdkconfig.usb-network`; `riscv32-esp-elf-size -A`):

| Section | Size |
|---------|-----:|
| flash text (`.flash.text`) | 201,656 B |
| flash rodata (`.flash.rodata`) | 45,968 B |
| DRAM data (`.dram0.data`) | 10,332 B |
| DRAM bss (`.dram0.bss`) | 55,668 B |
| high internal bss (`.dram1.bss`) | 256,264 B |

The internal RAM is `sram_low` (183,248 B) and `sram_high` (393,216 B) in the map. After the static data, the heap starts at `0x4ff21580` in
the low part and at `0x4ff7e910` in the high part (`_heap_start_low` and `_heap_start_high`), which leaves about 180 KB for the heap and the
thread stacks at link time. That is the link-time figure: the free heap at run time is not measured.

**Checked on the board** (Windows 11): the enumeration at 480 Mbit/s without a driver; the lease `192.168.7.100`, with the PC's default route unchanged;
every service, and all of them at once, with no wrong byte and no dropped frame.

**Not checked:** a replug of the cable, the PC's sleep and wake, a full-speed host, Linux and macOS, the free heap at run time and the NCM copy cost.


## Layout

```
.demo/ESP32P4/
├── CMakeLists.txt                 ← ESP-IDF project
├── sdkconfig.defaults
├── main.cpp                       ← entry point (app_main)
├── main/
│   ├── CMakeLists.txt             ← ESP-IDF component: sources and include paths
│   ├── Kconfig.projbuild          ← the VHAL_DEMO_RAW_PSRAM and VHAL_DEMO_WEBSOCKET_CLIENT options
│   └── idf_component.yml          ← esp_wifi_remote and esp_hosted, with the WebSocket client test only
├── Bsp/
│   ├── Bsp.h / Bsp.cpp            ← the USB adapter and the system tick
│   └── VHALConfig.h               ← VHAL configuration (no VHAL console)
└── Application/
    ├── Application.h / .cpp
    ├── AppThreads/MainTask.h      ← the task that runs the demo
    ├── AppThreads/WebSocketClientTask.h   ← the task that runs the WebSocket client test
    ├── DemoWebSocketClient/       ← the WebSocket client test
    └── DemoVubSd/
        ├── DemoVubSd.h / .cpp     ← the USB device, the Vub stack and the transfers
        ├── Descriptors/VubSdP4Descriptors.h
        └── Storage/SdStorage.h / .cpp   ← the card, its power and its byte view
```

The loop of `DemoVubSd::Run()` calls the USB device's `Process()` and the stack's `Process()`, then sleeps 1 ms with `OS::Rtos::Sleep()`.
The demo always runs under the RTOS (`VHAL_RTOS_FREERTOS` in `Bsp/VHALConfig.h`), so it uses the RTOS sleep, and the idle task
runs and the task watchdog is fed.

The sleep is skipped while the demo is busy, so a high-speed transfer is not capped at one pass per millisecond. The demo is busy while a
download or an upload is open, or while a file get runs. While busy, the loop runs its passes back to back and still sleeps 1 ms at least
every 100 ms (`BusySleepIntervalMilliseconds`, timed with `System::GetMs()`), so the idle task runs and the watchdog is fed. When the demo
is not busy, it sleeps 1 ms on every pass.
