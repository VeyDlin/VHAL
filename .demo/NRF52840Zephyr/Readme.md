# nRF52840 Zephyr demo: two VHAL threads over RTT

A first demo of VHAL on Zephyr. It runs two VHAL threads on the Zephyr kernel and prints their counters over an RTT channel. Thread A prints `thread A <n>` every 500 ms at normal priority, and thread B prints `thread B <n>` every 1000 ms at belowNormal priority. Both counters start at 1 and count up without gaps.

The board is an nRF52840 board with the Adafruit UF2 bootloader. The board definition `nrf52840_uf2` is in the `boards/` folder of this demo. It keeps the bootloader and the MBR as they are.

## Layout

| Path | Content |
|------|---------|
| `main.cpp` | `Bsp::Init()` and `Application::Init()`, nothing else |
| `Bsp/` | `Bsp::Init()` starts VHAL's System; `VHALConfig.h` selects the Zephyr port and the Zephyr OS layer |
| `Application/` | The two threads and their start |
| `boards/nrf52840_uf2/` | The board definition: the devicetree, the defconfig and the HWMv2 files |
| `prj.conf` | The VHAL and C++23 options, and the RTT buffer size |

## Workspace

The build needs the pinned Zephyr workspace. Create it once with `python zephyr/install.py --workspace <folder> --sdk zephyr`, then activate it with `source <folder>/vhal-env.sh` (on Windows, `<folder>\vhal-env.cmd`).

### Add-ons

`--with <add-on>` adds an add-on to the workspace. It may be given more than once. Each add-on belongs to one SDK, and the installer refuses an add-on given with another SDK. A run without an add-on that the workspace already has keeps that add-on's projects, so a later run only adds what is new.

| Add-on | SDK | What it is | Size | Needed when |
|--------|-----|------------|------|-------------|
| `bluetooth-security` | `zephyr` | The west projects `mbedtls` and `tf-psa-crypto`, the cryptography that Zephyr's Bluetooth host uses for pairing and encryption. Both are open source | About 37 MB | The application pairs or encrypts a Bluetooth LE link |
| `radio-simulator` | `zephyr` | BabbleSim, the simulated radio, with its channel and modem models and the hardware models of `nrf_hw_models`. Open source. Linux only: the compiler needs its 32-bit libraries (on Ubuntu the packages `gcc-multilib` and `g++-multilib`) | About 25 MB | Radio tests on Linux, without hardware. Not needed for the firmware build |

After the update, the installer runs `make everything` in `tools/bsim` for `radio-simulator`, and `vhal-env.sh` then exports `BSIM_OUT_PATH` and `BSIM_COMPONENTS_PATH`. On Windows the installer refuses `radio-simulator`.

```
python zephyr/install.py --workspace <folder> --sdk zephyr --with bluetooth-security --with radio-simulator
```

`--check` with an add-on reports each of its projects that the workspace does not record as a mismatch.

## Build

From the VHAL checkout, with the workspace active:

```
west build -p -b nrf52840_uf2 -d build-demo .demo/NRF52840Zephyr
```

The build prints the FLASH and RAM use of the image. Then check the image:

```
python zephyr/check_image.py --hex build-demo/zephyr/zephyr.hex --config build-demo/zephyr/.config --dts build-demo/zephyr/zephyr.dts
```

It exits 0 when the image is safe. It exits 1, with one line per problem, when a record lies in UICR or below `0x26000`, or when a configuration or devicetree option would lock or repurpose the board's reset pin or NFC pins.

## Flash

The image is linked at `0x26000`, above the bootloader and the MBR. Nothing below `0x26000` is written, and nothing in UICR is written. Do not run a mass erase: it removes the bootloader.

### UF2

The board's bootloader accepts UF2 files. The board definition does not make a UF2 file in the build, so convert the hex file with the workspace's `uf2conv.py` (family ID `0xADA52840`, the nRF52840):

```
python "$ZEPHYR_BASE/scripts/build/uf2conv.py" -c -f 0xADA52840 -o build-demo/zephyr/zephyr.uf2 build-demo/zephyr/zephyr.hex
```

Double-tap the reset button to start the bootloader. Its drive appears on the host. Copy `build-demo/zephyr/zephyr.uf2` to that drive. The board restarts with the demo.

### SWD

An ST-Link wired to the board's SWD pins works with OpenOCD:

```
openocd -f interface/stlink.cfg -f target/nrf52.cfg -c "program build-demo/zephyr/zephyr.hex verify reset exit"
```

`program` erases only the sectors that the hex file touches. Do not add `nrf5 mass_erase`.

## Read the output

The console is SEGGER RTT, channel 0. Start the RTT server in OpenOCD, then connect to it over TCP:

```
openocd -f interface/stlink.cfg -f target/nrf52.cfg -c "init" -c "rtt setup 0x20000000 0x40000 \"SEGGER RTT\"" -c "rtt start" -c "rtt server start 9090 0"
```

Connect to `localhost` port `9090` with any terminal. Over 10 s the output has about 20 `thread A` lines and about 10 `thread B` lines.


## BLE Loop Check

The BLE loop check (`.demo/Shared/BleLoop`, the same code as on the ESP32) replaces the thread demo when `CONFIG_VHAL_DEMO_BLE_LOOP` is set. The option is in `Kconfig` of this folder, and the overlay `ble-loop.conf` sets it with the Bluetooth host and the VHAL adapter. The thread demo stays the default. Two boards run the check together: one as the central, the other as the peripheral. The board part is `Application/DemoBleLoop/`.

Build the central board, and the peripheral board with its second overlay:

```sh
west build -b nrf52840_uf2 -- -DEXTRA_CONF_FILE=ble-loop.conf
west build -b nrf52840_uf2 -p -- -DEXTRA_CONF_FILE="ble-loop.conf;ble-loop-peripheral.conf"
```

The boards must be within a few metres of each other while the check runs: the central scans for the peripheral's advertisements, and the link is over the air only. The console is RTT, as in the thread demo.

The cases, the round and the output are those of the ESP32 part: the central runs twelve cases in each round (`scan`, `connect`, `discover`, `read`, `write`, `writeWithoutResponse`, `notify`, `indicate`, `unsubscribe`, `disconnect`, `connections`, and `protected value`), prints `PASS name` or `FAIL name: reason` for each, a `SKIP` line for a case the port cannot run, and `RESULT n passed, m failed, k skipped` at the end of each round. The protected value case is skipped unless the security manager (`CONFIG_BT_SMP`) is in the build, since the port refuses an encrypted characteristic without it. The unused stack of the central thread is printed by the last case; the free heap is not reported on this chip.


## BLE Simulator Suite

`zephyr/tests/ble` runs the BLE adapter on Zephyr's simulated radio (BabbleSim), with no board. `run.sh` builds its programs for `nrf52_bsim` and runs each case as one simulation of two or three devices. Every device decides for itself and ends with its result as its exit status. The suite needs the workspace of `zephyr/install.py` with the add-ons `bluetooth-security` and `radio-simulator`, and runs on Linux.

```sh
. "$HOME/zws/vhal-env.sh"
bash zephyr/tests/ble/run.sh ble-logs            # all cases
bash zephyr/tests/ble/run.sh ble-logs client     # one or more cases
bash zephyr/tests/ble/run.sh --list
```

The run prints one line per case, passed or failed with its seconds. A failed case also prints the last 40 lines of each device's log, from the output folder. The cases cover:

- `encrypted`, `wrong-passkey`, `event-order`, `bonded`, `not-bonded`, `subscribe`, `two-centrals`, `stop-in-callback`, `stop-from-thread`: the VHAL peripheral against a Zephyr central, for encryption, pairing, the order of the events, bonds, subscriptions, two centrals, and `Stop()` from a callback and from another thread.
- `loop`, `loop-open`: the peripheral and the central of the BLE loop check, in two devices, with and without the security manager.
- `client`, `client-asan`: the GATT client, against a Zephyr peripheral, with the 79 checks of its bench; the second one built with ASan.
- `both-roles`: one device as central and peripheral. The advertising ends after its duration, and a connection of the central role does not end it.
- `bond-restart`: the bonds of a first run, kept in the simulated flash, are used by a second run.
