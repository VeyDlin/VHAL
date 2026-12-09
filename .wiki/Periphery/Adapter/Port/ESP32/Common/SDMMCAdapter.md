# SDMMCAdapter

An SD card on the ESP32 SDMMC host, as an `IBlockDevice`. The adapter wraps ESP-IDF's `sdmmc_host` (the slot) and `sdmmc_cmd` (the card probe and the sector transfers). The SD protocol is the driver's: the adapter sends no command itself.

Header: `#include <Adapter/Port/ESP32/Common/SDMMCAdapterESP.h>`, included by the port when `VHAL_ESP32_SDMMC` is defined. The ESP-IDF components are `esp_driver_sdmmc` and `sdmmc` in the `REQUIRES` list of `main/CMakeLists.txt`.

Alias: `ASDMMC` is `SDMMCAdapterESP`. The interface is [IBlockDevice](../../../../../Common/Drivers/Memory/BlockDevice/README.md).

## Parameters

```cpp
struct Pins {
    int clk = 0;
    int cmd = 0;
    int d0 = 0;
    int d1 = 0;
    int d2 = 0;
    int d3 = 0;
};

struct Parameters {
    int slot = SDMMC_HOST_SLOT_0;
    uint8 busWidth = 4;
    uint32 frequencyKhz = SDMMC_FREQ_DEFAULT;
    Pins pins;
    sd_pwr_ctrl_handle_t powerControl = nullptr;
};
```

| Field | Description |
|-------|-------------|
| `slot` | `SDMMC_HOST_SLOT_0` or `SDMMC_HOST_SLOT_1` |
| `busWidth` | Data lines in use: `1` or `4`. Any other value is `invalidParameter` |
| `frequencyKhz` | Card clock limit of the host, in kHz |
| `pins` | The clock, command and data pins. A pin left at `0` is not set. When every pin is unset the driver uses the slot's IOMUX pins |
| `powerControl` | The card's supply handle from `sd_pwr_ctrl_new_on_chip_ldo()`. The adapter passes it to the host and never frees it. `nullptr` when the supply needs no control |

Slot 0 of the ESP32-P4 has no GPIO matrix: `SDMMC_LL_SLOT_SUPPORT_GPIO_MATRIX(0)` is `0` (`components/hal/esp32p4/include/hal/sdmmc_ll.h:89`). The driver does not refuse other pins on slot 0. When a pin differs from its IOMUX pin, `sdmmc_host_init_slot()` switches the slot to GPIO-matrix routing and returns `ok` (`esp_driver_sdmmc/src/sdmmc_host.c:673-692`). The adapter therefore refuses such a set with `invalidParameter` before it calls IDF, using the same macro, so the check follows each target: the ESP32 has no matrix on slot 0 too (`hal/esp32/include/hal/sdmmc_ll.h:86`), and the ESP32-S3 has one (`hal/esp32s3/include/hal/sdmmc_ll.h:86`). A slot-0 set is accepted when every pin is unset (the IOMUX pins are used), or when the lines the bus width uses all name their IOMUX pins. Slot 1 accepts any pin.

## Interface

| Method | Returns | Description |
|--------|---------|-------------|
| `SetParameters(Parameters)` | `ResultStatus` | Takes the slot, probes the card and reads its geometry |
| `Deinitialization()` | `ResultStatus` | Releases the slot (see below) |
| `GetBlockSize()` | `uint32` | The card's sector size: 512 bytes for an SD card |
| `GetBlockCount()` | `uint32` | The card's sector count |
| `Read(firstBlock, data)` | `ResultStatus` | Reads whole blocks |
| `Write(firstBlock, data)` | `ResultStatus` | Writes whole blocks |
| `Sync()` | `ResultStatus` | `ok` once the card is present. The adapter keeps no write cache |
| `IsReadOnly()` | `ResultStatus` | Always `ok`: the board has no write-protect line |
| `IsPresent()` | `ResultStatus` | `ok` while the card is held, `notExist` when it is not |

## Status

| Case | Status |
|------|--------|
| Card does not answer its probe | `notExist` from `SetParameters()`. The slot is released |
| Sector size above 512 bytes | `notSupported`. The slot is released |
| Range past the last block | `outOfRange` |
| Span that is not a whole number of blocks | `invalidParameter` |
| Read CRC failure | `readError` |
| Write CRC failure | `writeError` |
| Probe or transfer timeout | `timeout` |
| Not initialised, or deinitialised | `noInit` |

## Card and Presence

The board has no card-detect line, so the card is present from a successful `SetParameters()` until `Deinitialization()`. A card that is removed later shows as an error from the next transfer, not as `notExist`.

## Buffers

A span goes to the driver whole, in one transfer, when both hold:

- its first and last bytes lie in internal DMA-capable memory (`esp_ptr_dma_capable`);
- IDF's own check accepts it: `host.check_buffer_alignment` (`esp_driver_sdmmc/src/sdmmc_host.c:1287-1316`). The check requires the address and the size to be multiples of the internal-memory data-cache line that `esp_cache_get_alignment()` reports (`esp_mm/esp_cache_msync.c:269-284`), or of 4 when that line is 0.

The internal line, per target (`CACHE_LL_LEVEL_INT_MEM` is 1 in every `cache_ll.h`; `SOC_CACHE_INTERNAL_MEM_VIA_L1CACHE` decides whether the line is read at all, `hal/cache_hal.c:321-327`):

| Target | Internal-memory data-cache line | Source |
|--------|--------------------------------|--------|
| ESP32-P4 | 64 | `hal/esp32p4/include/hal/cache_ll.h:931-936` (`cache_ll_l1_dcache_get_line_size`), `soc/esp32p4/include/soc/soc_caps.h:171` |
| ESP32 | none, check falls back to 4 | `hal/esp32/cache_hal_esp32.c:61-72` (returns 0 for internal memory) |
| ESP32-S3 | none, check falls back to 4 | `soc/esp32s3/include/soc/soc_caps.h` has no `SOC_CACHE_INTERNAL_MEM_VIA_L1CACHE`; `hal/cache_hal.c:324-326` returns 0 for internal memory |

The other targets have no SDMMC host (`SOC_SDMMC_HOST_SUPPORTED` is not set in their `soc_caps.h`). Their `cache_ll.h` line functions read the instruction, data or flash cache line through ROM calls (`Cache_Get_ICache_Line_Size`, `Cache_Get_DCache_Line_Size`, `Cache_Get_Line_Size`), and the values are not constants in the tree. Without `SOC_CACHE_INTERNAL_MEM_VIA_L1CACHE` those functions are not asked about internal memory.

Any other span (in PSRAM, not in DMA-capable memory, or failing the check) is moved one block at a time through the adapter's own one-block buffer. That buffer is `alignas(64)`, the largest line of the targets, so it passes the check on every target, and the driver never allocates a DMA bounce block for it. The one-block buffer is a member, so the adapter object must lie in internal memory, as a global or static in the BSP does. The P4 driver can also DMA PSRAM when the buffer is cache-aligned (`SOC_SDMMC_PSRAM_DMA_CAPABLE`); the adapter does not use that path.

IDF has its own fallback for a failing buffer (`sdmmc_read_sectors()`, `sdmmc_cmd.c:593-623`): it allocates a DMA heap block for each call and returns `ESP_ERR_NO_MEM` when the heap is short. The adapter avoids that path.

## Power

The IDF power control for the card's IO supply is `sd_pwr_ctrl_new_on_chip_ldo()`, which takes an on-chip LDO channel (`components/sdmmc/include/sd_pwr_ctrl_by_on_chip_ldo.h`, line 22). The BSP passes the handle to the adapter's `powerControl`. The BSP must not also take that LDO channel through `LDOAdapter`. The power driver acquires its channel as adjustable (`components/sdmmc/sd_pwr_ctrl/sd_pwr_ctrl_by_on_chip_ldo.c:42`, acquired at line 45). An adjustable channel admits one reference: `esp_hw_support/ldo/esp_ldo_regulator.c:59-69` refuses an adjustable acquisition while the channel has a reference, and lines 74-76 refuse a non-adjustable user of an adjustable channel. So an `LDOAdapter` on the same channel, acquired first or second, makes one of the two acquisitions fail.

## Deinitialization

`Deinitialization()` releases the slot with `sdmmc_host_deinit_slot()`. The IDF host goes down with the last slot in use, so a slot another adapter holds keeps the host up. The adapter does not call the forced `sdmmc_host_deinit()`, which would stop that slot. The power handle belongs to the BSP and stays allocated. A failed release returns `error` with the slot kept, and a second call finishes the work. Until the next successful `SetParameters()`, every operation returns `noInit`. The destructor releases an initialised adapter.

## Usage Example

The slot 0 pins are the ESP32-P4 IOMUX pins of the SDMMC slot 0 (`components/soc/esp32p4/include/soc/sdmmc_pins.h`, lines 9 to 14). The card supply comes from the on-chip LDO channel that `sd_pwr_ctrl_by_on_chip_ldo.h` names as the SDMMC IO supply (channel 4).

```cpp
// The power control of the card's IO supply, from on-chip LDO channel 4. The BSP owns the handle.
sd_pwr_ctrl_ldo_config_t ldoConfig = { .ldo_chan_id = 4 };
sd_pwr_ctrl_handle_t cardPower = nullptr;
sd_pwr_ctrl_new_on_chip_ldo(&ldoConfig, &cardPower);

// Slot 0, 4-bit, 20 MHz, on the IOMUX pins.
ASDMMC card;
card.SetParameters({
    .slot = SDMMC_HOST_SLOT_0,
    .busWidth = 4,
    .frequencyKhz = 20000,
    .pins = {
        .clk = 43,
        .cmd = 44,
        .d0 = 39,
        .d1 = 40,
        .d2 = 41,
        .d3 = 42,
    },
    .powerControl = cardPower,
});

uint8 block[512];
card.Read(0, std::span<uint8>(block));
```

## Tests

The host tests are in `Periphery/Adapter/Port/ESP32/.test/TestSDMMCAdapter.cpp`, on the IDF stubs in `.test/shim/driver/sdmmc_host.h`, `.test/shim/sdmmc_cmd.h` and `.test/shim/sd_pwr_ctrl_by_on_chip_ldo.h`. The stubs model a card as an array of sectors and keep every call and transfer, and they inject a missing card and a read or write error. Run them with `./test.cmd ESP32`.
