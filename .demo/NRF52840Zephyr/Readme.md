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
