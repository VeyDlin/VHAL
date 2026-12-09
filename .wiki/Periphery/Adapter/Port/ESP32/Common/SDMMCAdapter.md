# SDMMCAdapter

An SD card on the ESP32 SDMMC host, as an `IBlockDevice`. The adapter wraps ESP-IDF's `sdmmc_host` (the slot) and `sdmmc_cmd` (the card probe and the sector transfers). The SD protocol is the driver's: the adapter sends no command itself.

Header: `#include <Adapter/Port/ESP32/Common/SDMMCAdapterESP.h>`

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

Slot 0 of the ESP32-P4 has IOMUX pins only: `SDMMC_LL_SLOT_SUPPORT_GPIO_MATRIX(0)` is `0` (`components/hal/esp32p4/include/hal/sdmmc_ll.h:89`). Slot 1 routes through the GPIO matrix. The driver does not refuse other pins on slot 0. When a pin differs from its IOMUX pin, `sdmmc_host_init_slot()` switches the slot to GPIO-matrix routing and returns `ok` (`esp_driver_sdmmc/src/sdmmc_host.c:673-692`), so the caller must give the IOMUX pins for slot 0.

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

The driver needs a DMA-capable buffer that is 4-byte aligned (`esp_driver_sdmmc/include/driver/sdmmc_host.h`, `sdmmc_host_do_transaction()`). The adapter applies this rule to each span:

- A span in internal memory, whose first and last bytes are DMA capable, that starts at a 4-byte address and whose size is a multiple of 4, goes to the driver whole, in one transfer.
- Any other span (in PSRAM, or not 4-byte aligned) is moved one block at a time through the adapter's own one-block buffer. That buffer is internal and aligned. The adapter does not refuse the span.

The P4 driver can also DMA PSRAM when the buffer is cache-aligned (`components/soc/esp32p4/include/soc/soc_caps.h`, `SOC_SDMMC_PSRAM_DMA_CAPABLE`). The adapter does not use that path.

The one-block buffer is a member, so the adapter object must lie in internal memory, as a global or static in the BSP does.

The IDF driver has its own fallback for this case (`sdmmc_read_sectors()`, `sdmmc_cmd.c:593-623`): it allocates a DMA heap block for each call and returns `ESP_ERR_NO_MEM` when the heap is short. The adapter's one-block buffer avoids that allocation.

## Power

The IDF power control for the card's IO supply is `sd_pwr_ctrl_new_on_chip_ldo()`, which takes an on-chip LDO channel (`components/sdmmc/include/sd_pwr_ctrl_by_on_chip_ldo.h`). That driver acquires its channel as an adjustable channel. An adjustable channel takes one reference, so a channel that `LDOAdapter` or another user already holds makes the acquisition fail, and the reverse also holds. The BSP should give the channel to the power control driver and not to `LDOAdapter`.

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
