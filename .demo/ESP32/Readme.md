# Creating an ESP32 + VHAL Project (ESP-IDF)

This example uses `ESP32-C3`, but the instructions apply to any ESP32 chip supported by ESP-IDF.

Reference: `.demo/ESP32/`, a ready-made project with the same Application structure as `.demo/STM32G0/`. The main task prints a greeting, toggles an LED and prints `Blink` every second. The watchdog task is off by default (`Application::useWatchDog`).


## Requirements

| Tool | Purpose |
|---|---|
| **ESP-IDF** 5.5 | Toolchain, build system, FreeRTOS |


## Project Structure

```
MyProject/
├── VHAL/                          ← framework (submodule)
├── main.cpp                       ← entry point (app_main)
├── main/
│   └── CMakeLists.txt             ← ESP-IDF component: sources and include paths
├── Bsp/
│   ├── Bsp.h                      ← peripheral declarations
│   ├── Bsp.cpp                    ← peripheral definitions and initialization
│   └── VHALConfig.h               ← VHAL configuration
├── Application/
│   ├── Application.h / .cpp
│   └── AppThreads/
│       ├── MainTask.h
│       └── McuWatchDogTask.h
├── partitions.csv                 ← partition table, selected by sdkconfig.defaults
├── CMakeLists.txt                 ← ESP-IDF project
└── sdkconfig.defaults
```

Inside the VHAL repository the demo uses the enclosing checkout. In your own project, place VHAL in `VHAL/` or pass its path: `idf.py -D VHAL_DIR=/path/to/VHAL build`.

An adapter may need its ESP-IDF component in the `REQUIRES` list of `main/CMakeLists.txt`. The verified case is `esp_adc` for `VHAL_ESP32_ADC`. The Wi-Fi and socket adapters need `esp_wifi esp_netif esp_event nvs_flash` for `VHAL_ESP32_WIFI`, `lwip esp-tls mbedtls` for `VHAL_ESP32_SOCKET`, and `bt nvs_flash` for `VHAL_ESP32_BLE`. The BLE adapter also needs NimBLE enabled in sdkconfig (`CONFIG_BT_NIMBLE_ENABLED`). The partition adapter (`VHAL_ESP32_PARTITION`) needs `esp_partition spi_flash`, which `main/CMakeLists.txt` lists.


## VHALConfig.h

```cpp
#define VHAL_ESP32
#define VHAL_ESP32_UART
#define VHAL_ESP32_IWDG

#define VHAL_RTOS
#define VHAL_RTOS_FREERTOS

#define VHAL_SYSTEM_CONSOLE
```

The list of `VHAL_ESP32_*` peripherals is in `.wiki/VHAL/3. VHAL Config.md`. Do not define `VHAL_RUNTIME` or `VHAL_SYSTEM_CONSOLE_RUNTIME`: ESP-IDF provides its own runtime.


## main.cpp

```cpp
#include <Application.h>


extern "C" void app_main() {
	Bsp::Init();
	Application::Init();
}
```


## Differences from the STM32 demo

- ESP-IDF sets up the clock and starts FreeRTOS before `app_main()`. `BSP::Init()` has no `InitSystem`/`InitClock`, and `Application::Init()` does not call `RTOS::Start()`.
- The VHAL system tick (`System::TickHandler()`) comes from a 1 ms `esp_timer` in `BSP::InitSystemTick()`.
- `System::Init()` already installs `System::rtosDelayMsHandle` on ESP32, so `Application::InitSystemHandle()` sets only `criticalErrorHandle`.
- Task stacks are in bytes under ESP-IDF, so `ThreadStatic` sizes are larger than in the STM32 demo.
- `ThreadStatic` needs static allocation in FreeRTOS. ESP-IDF 5 always enables it (`configSUPPORT_STATIC_ALLOCATION` is 1, and `CONFIG_FREERTOS_SUPPORT_STATIC_ALLOCATION` is a hidden option that is always `y`), so nothing needs setting. On a FreeRTOS without it, the build fails at the `static_assert` in `Periphery/OS/Port/FreeRTOS/Wrapper.h`.
- `AIwdg` is the ESP-IDF task watchdog (TWDT). `Start()` subscribes the calling task, so `Reset()` must be called from that task.
- FreeRTOS comes from ESP-IDF. Do not compile VHAL's FreeRTOS kernel; `main/CMakeLists.txt` adds the ESP-IDF FreeRTOS include paths that VHAL expects.
- The ESP-IDF console is off (`CONFIG_ESP_CONSOLE_NONE`), so `AUart` owns UART0.


## Board

Defaults in `Bsp/Bsp.cpp`: LED on GPIO4 (active high, external LED with a series resistor), UART0 on the chip's default pins (`U0TXD_GPIO_NUM` and `U0RXD_GPIO_NUM` from `soc/uart_pins.h`: GPIO21 and GPIO20 on the ESP32-C3, GPIO1 and GPIO3 on the ESP32) at 115200 baud. Connect a 3.3 V USB-UART adapter to see the output. For another board, change the pins in `BSP.cpp`; for another chip, run `idf.py set-target <chip>`.


## Build and Flash

```sh
cd .demo/ESP32
idf.py build
idf.py -p PORT flash monitor
```


## WebSocket Server

The option "Run the WebSocket server demo instead of the blink demo" (`CONFIG_VHAL_DEMO_WEBSOCKET_SERVER`, menuconfig → "VHAL demo: WebSocket server") replaces the blink task with `DemoWebSocketServer::Run()` (`Application/DemoWebSocketServer/`). It needs a chip with a Wi-Fi radio, and it defines `VHAL_ESP32_WIFI` and `VHAL_ESP32_SOCKET` in `Bsp/VHALConfig.h`.

- A WPA2 access point, by default `VHAL-WS-TEST` with the password `vhal-ws-test-1234` (`CONFIG_VHAL_DEMO_WIFI_SSID`, `CONFIG_VHAL_DEMO_WIFI_PASSWORD`). Its address is 192.168.4.1.
- An `HttpServer` on port 80 with `GET /hello`, which answers `hello`.
- A WebSocket route on `/ws` with two sessions. A text or binary message of up to 8192 bytes is echoed. A text message `broadcast:<text>` is sent as `<text>` to every open session.

The console prints one line per session that opens or closes, with its close code. The ESP32-P4 demo has the matching client test (`.demo/ESP32P4/Readme.md`, "The WebSocket client test").


## Partition Store

The option "Run the partition store demo instead of the blink demo" (`CONFIG_VHAL_DEMO_PARTITION_STORE`, menuconfig → "VHAL demo: partition store") replaces the blink task with `DemoPartitionStore::Run()` (`Application/DemoPartitionStore/`). It excludes the WebSocket server demo, and it defines `VHAL_ESP32_PARTITION` in `Bsp/VHALConfig.h`.

- The partition table is `partitions.csv`: `nvs` 24 KB, `phy_init` 4 KB, a 1 MB factory app, and `storage`, a 64 KB data partition with subtype `0x40`. `sdkconfig.defaults` sets `CONFIG_PARTITION_TABLE_CUSTOM=y`, so the build uses this file.
- An `sdkconfig` generated before this change keeps the single-app table, and then `storage` is not found. The demo prints the status and halts. Delete `sdkconfig`, or run `idf.py fullclean`, and build again.
- The demo opens `storage` with `PartitionFlashESP`, and keeps a counter in a `KeyValueStore` under key 1. Each start reads the counter, adds one, writes it, reads it back and prints `Counter: <n>` on UART0. The counter survives a reset.
- ESP-IDF does not read back a write by default (`CONFIG_SPI_FLASH_VERIFY_WRITE` is off, `components/spi_flash/Kconfig:197-200`). The store reads back what it writes.
- A sector erase, and each write chunk of up to 8192 bytes, holds the cache of the flash off on both CPUs and holds the interrupts that are not in IRAM off (`components/spi_flash/cache_utils.c:89-123`). An interrupt on the same flash must be in IRAM and must not depend on flash timing.


## LED Strip

The option "Run the LED strip demo instead of the blink demo" (`CONFIG_VHAL_DEMO_LED_STRIP`, menuconfig → "VHAL demo: LED strip") replaces the blink task with `DemoLedStrip::Run()` (`Application/DemoLedStrip/`). It excludes the other two demos, and it defines `VHAL_ESP32_RMT` in `Bsp/VHALConfig.h`.

- The demo drives four WS2812B or SK6812 pixels through `RmtLedTransport`, and moves one lit pixel along the strip every 200 ms.
- `CONFIG_VHAL_DEMO_LED_STRIP_PIN` is the pin of the strip's data input: GPIO10 on the ESP32-C3, where GPIO18 is a line of the USB port, and GPIO18 on the other chips.
- The chip must have the RMT peripheral. The wiki page of `RmtAdapter` lists the chips and their limits, and the page of the driver gives the input level that each LED part needs from a 3.3 V output.


## Network Loop Self-Test

The option "Run the network loop self-test instead of the blink demo" (`CONFIG_VHAL_DEMO_NETWORK_LOOP`, menuconfig → "VHAL demo: network loop self-test") replaces the blink task with `DemoNetworkLoop::Run()` (`Application/DemoNetworkLoop/`). The platform-independent part is in `.demo/Shared/NetworkLoop/`, which includes only VHAL headers. It excludes the other demos.

- Two complete TCP/IP stacks in the chip, joined by a wire in memory. Each has an `RtosRunner` thread, and the clients, servers and gate threads of the cases are threads of their own. No network and no PC are needed: the output is UART0 at 115200 baud.
- The defaults of the demo do not select it. Build it with the defaults file that selects it, `sdkconfig.network-loop`:

```sh
cd .demo/ESP32
idf.py -D IDF_TARGET=esp32 -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.network-loop" build
idf.py -p PORT -b 115200 flash monitor
```

- `sdkconfig.network-loop` selects the chip (`esp32`), the option, the optimization for speed, the flash at 80 MHz, the panic text on UART0 with a watchpoint at the end of each stack, and the idle-task watchdogs off, since the gate case keeps one core busy. The kernel is the one of ESP-IDF, as in the other demos. It pins a task only when the task is created, so the gate case leaves the choice of the cores to the scheduler. With the Amazon SMP kernel (`CONFIG_FREERTOS_SMP`) it pins its two threads to one core each.
- The cases are in the order of the round: echo of one byte, 1000 round trips; transfer of 1 MB each way with every byte checked; the same with one frame lost; four connections in four threads; 100 HTTP requests; the gate in both directions; the control of the gate; three closes of a waiting call from another thread; the unused stacks.
- Each case prints its numbers and then `PASS name` or `FAIL name: reason`. A round ends with `RESULT n passed, m failed`, and the next round starts 30 seconds after the start of this one, with its number. The control prints numbers with no verdict.
- Measured on an ESP32 (two cores, 160 MHz, ESP-IDF 5.5.2, optimized for speed): six rounds with 11 of 11 passed, 100 HTTP requests in 0.19 s, and the same free heap (166,776 bytes) after each round. A transfer runs at 2.12 Mbit/s each way at once through both stacks, with the flash at 80 MHz. The code is fetched from the flash, so its speed counts: with 40 MHz an earlier build was a quarter slower. The image is 320 KB. The deepest stack is the HTTP server's: 2,304 of its bytes were used in a debug build and 1,696 in this one, so a thread that serves HTTP on the ESP32 needs 4 KB.


## BLE Loop Check

The option "Run the BLE loop check instead of the blink demo" (`CONFIG_VHAL_DEMO_BLE_LOOP`, menuconfig → "VHAL demo: BLE loop check") replaces the blink task with `DemoBleLoop::Run()` (`Application/DemoBleLoop/`). The platform-independent part is in `.demo/Shared/BleLoop/`, which includes only VHAL headers. It excludes the other demos, and it needs two boards: one runs the central role, the other the peripheral role.

- The peripheral serves one service with nine characteristics and a second service with the protected value. It advertises as `VHAL-BleLoop`, restarts its advertising after each disconnect, and sends the numbers that the central asks for with a command written to a control characteristic.
- The central scans for the name and the service UUID, connects, discovers, and runs the cases in the order of the round. Each case prints its numbers, then `PASS name` or `FAIL name: reason`. A case that is skipped prints `SKIP name: reason`. A round ends with `RESULT n passed, m failed, k skipped`, and the next round starts 10 seconds later.
- The boards must be within a few metres of each other while the check runs: the central scans for the peripheral's advertisements, and a connection is kept over the air only. No wire between the boards is needed, and each board needs its own USB-UART for the console (UART0 at 115200 baud).

### Build

The defaults file `sdkconfig.ble-loop` selects the chip (`esp32`), the option, the NimBLE host with the central, peripheral, broadcaster, observer and GATT client roles, the BLE-only controller, and the panic text and watchpoint of `sdkconfig.network-loop`. The role is the next option: the central is the default, and the peripheral board sets `CONFIG_VHAL_DEMO_BLE_LOOP_PERIPHERAL=y` in a second defaults file, or in menuconfig under "VHAL demo: BLE loop check".

```sh
cd .demo/ESP32
idf.py -D IDF_TARGET=esp32 -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.ble-loop" build
idf.py -p PORT -b 115200 flash monitor
```

### The cases

Each round runs these cases over one connection, in this order:

1. `scan`: the advertised name and the service UUID are found, from the same address.
2. `connect`: the central reports `Connected`, and the MTU.
3. `discover`: the service by its UUID, the characteristics with their properties, and the user description of the notify characteristic. It reads the status of the peripheral as the baseline for the counts of case 10.
4. `read`: a constant value from flash, a value that the peripheral refreshes in its `onRead` (the second read is the first plus one), and a value of 200 bytes, longer than one PDU.
5. `write`: a write with a response, read back; a write of eight bytes into a four-byte value is refused, and the value is unchanged.
6. `writeWithoutResponse`: 50 writes of 20 bytes, each with its number. The peripheral counts them in order, and the central reads the counts.
7. `notify`: the peripheral sends 200 numbered values. A loss, a repetition and a wrong order are named with their number.
8. `indicate`: 20 numbered values, each confirmed. A value that comes as a notification fails the case.
9. `unsubscribe`: after the unsubscribe completes, the peripheral sends 20 values, and none arrives.
10. `disconnect`: the central disconnects, then the peripheral disconnects on a command. Both ends are counted, and the advertising restarts from the event each time. The peripheral's counts are read after the next connect and compared with the central's.
11. `connections`: ten connections in a row, each with a read. The last line gives the unused stack of the central thread and the free heap.
12. `protected value`: a characteristic that notifies only and needs an encrypted link. The subscription is refused over the open link, and no value arrives; or the stack pairs by itself, and the five values arrive in order. A value over an unencrypted link fails. The case is skipped when the port cannot encrypt.

### The output

```
round 1
  peripheral at 00:00:00:00:00:00
PASS scan
...
PASS connections
  free heap 166000 bytes
PASS protected value: subscription refused with status 1, no value arrived
RESULT 12 passed, 0 failed, 0 skipped
```

The peripheral board prints its own events (`connected`, `disconnected`) and the unused stack of its thread at each disconnect.
