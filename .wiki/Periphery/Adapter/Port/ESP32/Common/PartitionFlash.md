# PartitionFlash

A data partition of the ESP32 flash table, as an [IRawFlash](../../../../../Common/Drivers/Memory/RawFlash/Readme.md). The class wraps ESP-IDF's `esp_partition` API: the partition is found by its label in the table, and its reads, programs and erases go to the flash chip of the partition. The class reaches only the partition it found, and an application, bootloader or partition table entry is never found.

Header: `#include <Adapter/Port/ESP32/Common/PartitionFlashESP.h>`, included by the port when `VHAL_ESP32_PARTITION` is defined. The ESP-IDF components are `esp_partition` and `spi_flash` in the `REQUIRES` list of `main/CMakeLists.txt`.

Alias: `APartitionFlash` is `PartitionFlashESP`. The interface is [IRawFlash](../../../../../Common/Drivers/Memory/RawFlash/Readme.md).

The demo is `.demo/ESP32`, the partition store (`CONFIG_VHAL_DEMO_PARTITION_STORE`), and its table is `partitions.csv` in that folder.

## Interface

| Method | Returns | Description |
|--------|---------|-------------|
| `Init(label)` | `ResultStatus` | Finds the data partition with the label, and checks its size |
| `IsEncrypted()` | `bool` | The partition is encrypted. `false` before `Init` |
| `IsReadOnly()` | `bool` | The partition is read-only in the table. `false` before `Init` |
| `GetGeometry()` | `RawFlashGeometry` | Capacity 0 before `Init`, then the geometry below |
| `Identify(identity)` | `ResultStatus` | Reads the 24-bit ID of the partition's chip |
| `Read(address, data)` | `ResultStatus` | Reads `data.size()` bytes at the address |
| `Program(address, data)` | `ResultStatus` | Writes inside one program unit |
| `Erase(address)` | `ResultStatus` | Erases the 4 KB sector at the address |
| `EraseAll()` | `ResultStatus` | Erases the whole partition |
| `IsBusy()` | `bool` | Always `false` |
| `WaitReady(timeoutMs)` | `ResultStatus` | Always `ok` once initialised |

## Init

`Init` looks the partition up with `esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, label)`. The lookup matches the DATA type only, because ESP-IDF's type-any lookup would also return an application partition with the same label. The type filter is `components/esp_partition/partition.c:337`, and the label comparison is `:343`.

A failed `Init` leaves the object uninitialised, also when it was initialised before.

## Geometry

| Field | Plain partition | Encrypted partition |
|-------|-----------------|---------------------|
| `capacity` | The partition size | The partition size |
| `addressUnit` | 1 | 1 |
| `programSize` | 256 | 256 |
| `eraseSize` | 4096 | 4096 |
| `dieCount` | 1 | 1 |
| `writeUnit` | 1 | 16 |
| `rewrite` | `clearBits` | `once` |

An encrypted partition exists only when flash encryption is on at run time. ESP-IDF clears the flag on every partition otherwise (`components/esp_partition/partition.c:83-86`), so the flag in `partitions.csv` alone does not make a partition encrypted.

## Status

| Case | Status |
|------|--------|
| `Init(nullptr)` | `invalidParameter` |
| No DATA partition with the label, including an application partition with that label | `notExist` |
| Size 0, or a size that is not a multiple of 4096 | `invalidParameter` |
| Any call before `Init` | `noInit` |
| Range past the partition | `outOfRange` |
| `Read`, `Program` or `Erase` with an offset that is not 0 | `invalidParameter` |
| `Program` across a 256-byte unit | `invalidParameter`. The class checks this before ESP-IDF is called, because ESP-IDF does not check it (`components/esp_partition/partition_target.c:63-89`) |
| `Program` off the write unit of an encrypted partition | `invalidParameter`, checked in the class |
| `Erase` of an address that does not start a sector | `invalidParameter` |
| An empty `Read` or `Program` | `ok`, with no ESP-IDF call |

### ESP-IDF errors

| ESP-IDF error | Status |
|---------------|--------|
| `ESP_OK` | `ok` |
| `ESP_ERR_NOT_ALLOWED` (a read-only partition) | `accessError`. The block device reports `readOnly` for it |
| `ESP_ERR_NOT_SUPPORTED` | `notSupported` |
| `ESP_ERR_NO_MEM` | `outOfMemory` |
| `ESP_ERR_INVALID_ARG`, `ESP_ERR_INVALID_SIZE` | `invalidParameter` |
| `ESP_ERR_FLASH_NO_RESPONSE` (the chip does not answer) | `notExist` |
| Any other error | `error` |

`ESP_ERR_FLASH_NO_RESPONSE` is the same code as `ESP_ERR_INVALID_RESPONSE` (`components/hal/include/hal/esp_flash_err.h:29`).

## Identify

`Identify` calls `esp_flash_read_id` on the partition's chip. The 24-bit value is split as follows: bits 23:16 are the manufacturer, bits 15:8 the memory type and bits 7:0 the capacity code. The split into memory type and capacity code is the class's own; ESP-IDF gives one 24-bit value. `sfdpPresent` is `false`.

The ID is returned as read. The part is not matched to a named datasheet entry, so `notRecognized` never comes from this class. `RawFlashBlockDevice::IsPresent` returns `ok` when `Identify` returns `ok` or `notRecognized`, and otherwise the status of `Identify` (`Common/Drivers/Memory/BlockDevice/RawFlashBlockDevice.h:173-180`). The USB mass storage function reads that value as the medium's presence (`Common/Protocols/Usb/Class/Msc/MscFunction.h:1246`).

## Erase and program

`Erase` and `EraseAll` block until the sectors are erased (`components/spi_flash/esp_flash_api.c:709-764`). `EraseAll` erases the whole partition, and it cannot be stopped once it starts. Its time is the sum of the sector erases, and it is not measured on a device. `Program` writes inside the call. A write of more than 8192 bytes is made in chunks (`components/spi_flash/esp_flash_api.c:34-38`).

## Context

- **Thread context only.** An interrupt handler must not call the class.
- **Cache and interrupt window.** For the main flash, a write or an erase turns the cache off on both CPUs, and the other CPU spins in an IPC callback with its scheduler suspended (`components/spi_flash/spi_flash_os_func_app.c:112-157`, `components/spi_flash/cache_utils.c:89-123`). The interrupts that are not in IRAM are off on both CPUs for that time (`cache_utils.c:102`, `:183`). One window lasts one sector erase, or one write chunk. An interrupt on the same flash must be in IRAM and must not depend on flash timing. The window length is not measured.
- **Heap.** A read into a buffer that is not in internal memory makes ESP-IDF allocate a temporary buffer (`components/spi_flash/esp_flash_api.c:944-966`, `spi_flash_os_func_app.c:233-252`). On a PSRAM buffer, `ESP_ERR_NO_MEM` is `outOfMemory`. The partition table is read once, and each `Init` calls the lookup, which allocates an iterator (`components/esp_partition/partition.c:169`, `:287-291`).
- **Write verification.** ESP-IDF does not read back a write by default (`CONFIG_SPI_FLASH_VERIFY_WRITE`, `components/spi_flash/Kconfig:197-200`). The stores read back what they write: `KeyValueStore` does, and the block device does not.
- **Dangerous writes.** By default a write into an application, bootloader or partition table region aborts the device (`components/spi_flash/esp_flash_api.c:44-48`, `Kconfig:271-274`). `Init` refuses every partition that is not DATA, so the class does not reach that path.

## Encrypted partitions

An encrypted read goes through a mapping of the flash on every call (`components/esp_partition/partition_target.c:41-57`). Its cost per call is not measured. An encrypted write needs an address and a size that are multiples of 16 (`components/spi_flash/esp_flash_api.c:1354-1366`), and the class checks that before ESP-IDF is called.

[RingStore](../../../../../Common/Utilities/Database/RingStore/Readme.md) refuses an encrypted partition: it needs `writeUnit` 1 and `clearBits`, so `Mount` returns `notSupported`. The store runs on a plain partition only. [KeyValueStore](../../../../../Common/Utilities/Database/KeyValueStore/KeyValueStore.md) runs on both kinds.

## Table

The partition table of the demo is `partitions.csv`. Its `storage` entry is a data partition of 64 KB, after a 1 MB factory app. The demo's `sdkconfig.defaults` sets `CONFIG_PARTITION_TABLE_CUSTOM=y`. An `sdkconfig` that was generated before that keeps the single-app table, and then `storage` is not found. Delete it, or run `idf.py fullclean`.

## Tests

The host tests are in `.test/TestPartitionFlashESP.cpp` of the ESP32 port. They run over a RAM model of the partition and the flash chip (`shim/esp_partition.h`, `shim/esp_flash.h`), with the same checks of ESP-IDF. The model erases to 0xFF and programs with AND. The tests run the class under `KeyValueStore`, and reopen the stored data through a second object on the same label. They mount a `RingStore` on a plain partition and check that the encrypted one is refused (`notSupported`). They check the status of each ESP-IDF error.

Not tested on a device: the window of a sector erase, the duration of `EraseAll`, the cost of an encrypted read, and the NOR program and erase times of the chips in use.
