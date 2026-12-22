#pragma once
#include <Drivers/Memory/RawFlash/IRawFlash.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <esp_err.h>
#include <esp_flash.h>
#include <esp_partition.h>
#include <span>


using APartitionFlash = class PartitionFlashESP;


// A data partition of the flash table as an IRawFlash, over ESP-IDF's esp_partition API. Init finds the partition by its label among the
// DATA partitions only, so an application, bootloader or partition table entry is never found, and a partition that is not a whole
// number of 4096-byte sectors is refused. Every DATA partition can be opened, the NVS, OTA data and PHY partitions too, and a write or
// an erase to one of them changes it: the caller chooses which partition it writes, and must not write the OTA data or NVS partition
// it does not own. The partition's own flash chip is the one that is used.
//
// Geometry: capacity is the partition size, addressUnit 1, programSize 256, eraseSize 4096 and dieCount 1. A plain partition has
// writeUnit 1 and the clearBits rule. An encrypted partition has writeUnit 16 and the once rule. The encrypted flag is read from the
// partition at Init, and it is set only when flash encryption is enabled at run time: without it ESP-IDF clears the flag for every
// partition (components/esp_partition/partition.c:83-86), so a csv flag alone does not make a partition encrypted. RingStore refuses an
// encrypted partition (writeUnit 16 and once), so it runs on a plain partition only.
//
// Read, Program and Erase check the range and the unit against the geometry before any ESP-IDF call. Program refuses a span that crosses
// a 256-byte unit, and on an encrypted partition an address or a size that is not a multiple of 16 (invalidParameter in both cases). ESP-IDF
// does not check either (components/esp_partition/partition_target.c:63-89). An empty span is ok and makes no ESP-IDF call.
//
// ESP-IDF statuses map as the table in the wiki page (Periphery/Adapter/Port/ESP32/Common/PartitionFlash.md). An ESP-IDF error that is not
// in the table is error. A read into a buffer that is not in internal memory (on the ESP32-P4, a PSRAM buffer) makes ESP-IDF allocate a
// temporary buffer, and then ESP_ERR_NO_MEM is outOfMemory (components/spi_flash/esp_flash_api.c:944-966, spi_flash_os_func_app.c:233-252).
//
// Erase and EraseAll block until the sectors are erased (components/spi_flash/esp_flash_api.c:709-764), so IsBusy is always false and
// WaitReady is ok once the partition is initialised. A program is one ESP-IDF write, in chunks of up to 8192 bytes
// (esp_flash_api.c:34-38, 1098-1218).
//
// While a write or an erase runs, the cache of the main flash is off on both CPUs and the other CPU spins in an IPC callback
// (components/spi_flash/spi_flash_os_func_app.c:112-157 and cache_utils.c:89-123). The interrupts that are not in IRAM are off on both
// CPUs for that time (cache_utils.c:102, 183). A window lasts one sector erase or one write chunk. An interrupt handler on the same
// chip must be in IRAM and must not depend on flash timing. The caller must not call from an interrupt.
//
// IDF does not check a write by default: CONFIG_SPI_FLASH_VERIFY_WRITE is off (components/spi_flash/Kconfig:197-200), so a failed program
// is not read back at this level. The stores read back what they write (KeyValueStore does).
//
// A write or an erase into an application, bootloader or partition table region aborts the device by default
// (components/spi_flash/esp_flash_api.c:44-48, Kconfig:271-274). Init refuses every partition that is not DATA, so the class never reaches it.
//
// Context: thread context only, like every IRawFlash. Init, Read, Program, Erase, EraseAll and Identify are not called from an interrupt.
class PartitionFlashESP : public IRawFlash {
private:
	static constexpr uint32 programBytes = 256U;
	static constexpr uint32 sectorBytes = 4096U;
	static constexpr uint32 encryptedWriteUnit = 16U;

	const esp_partition_t* partition = nullptr;


public:
	using IRawFlash::Read;


	// Finds the DATA partition with label. A nullptr label is invalidParameter, no DATA partition of that label is notExist, and a size
	// that is not a positive multiple of 4096 is invalidParameter. A refusal leaves the object uninitialised, also when it was initialised
	// before.
	ResultStatus Init(const char* label) {
		partition = nullptr;

		if (label == nullptr) {
			return ResultStatus::invalidParameter;
		}

		const esp_partition_t* found = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, label);
		if (found == nullptr) {
			return ResultStatus::notExist;
		}

		if (found->size == 0 || found->size % sectorBytes != 0) {
			return ResultStatus::invalidParameter;
		}

		partition = found;
		return ResultStatus::ok;
	}


	// True when the partition is encrypted. Always false before Init.
	bool IsEncrypted() const {
		if (partition == nullptr) {
			return false;
		}

		return partition->encrypted;
	}


	// True when the partition is read-only in the table. A write to it returns accessError. Always false before Init.
	bool IsReadOnly() const {
		if (partition == nullptr) {
			return false;
		}

		return partition->readonly;
	}


	RawFlashGeometry GetGeometry() const override {
		RawFlashGeometry geometry;
		if (partition == nullptr) {
			return geometry;
		}

		geometry.capacity = partition->size;
		geometry.addressUnit = 1;
		geometry.programSize = programBytes;
		geometry.eraseSize = sectorBytes;
		geometry.dieCount = 1;
		geometry.writeUnit = partition->encrypted ? encryptedWriteUnit : 1U;
		geometry.rewrite = partition->encrypted ? RewriteRule::once : RewriteRule::clearBits;

		return geometry;
	}


	// Reads the 24-bit ID of the partition's chip. The manufacturer is bits 23:16, the memory type 15:8 and the capacity code 7:0.
	// sfdpPresent is false, because the ID is not read from SFDP. A chip that does not answer is notExist.
	ResultStatus Identify(RawFlashIdentity& identity) override {
		identity = RawFlashIdentity{};
		if (partition == nullptr) {
			return ResultStatus::noInit;
		}

		uint32 id = 0;
		esp_err_t error = esp_flash_read_id(partition->flash_chip, &id);
		if (error != ESP_OK) {
			return ToResultStatus(error);
		}

		identity.manufacturer = static_cast<uint8>((id >> 16U) & 0xFFU);
		identity.memoryType = static_cast<uint8>((id >> 8U) & 0xFFU);
		identity.capacityCode = static_cast<uint8>(id & 0xFFU);
		identity.sfdpPresent = false;

		return ResultStatus::ok;
	}


	// Reads data.size() bytes at address. outOfRange past the partition, invalidParameter for an offset.
	ResultStatus Read(RawFlashAddress address, std::span<uint8> data) override {
		if (partition == nullptr) {
			return ResultStatus::noInit;
		}

		ResultStatus status = CheckRange(GetGeometry(), address, data.size());
		if (status != ResultStatus::ok) {
			return status;
		}

		if (data.empty()) {
			return ResultStatus::ok;
		}

		return ToResultStatus(esp_partition_read(partition, address.unit, data.data(), data.size()));
	}


	// Programs data at address. The span must lie in one 256-byte unit, and on an encrypted partition its address and size must be
	// multiples of 16. Otherwise invalidParameter, and no ESP-IDF call is made. A read-only partition is accessError.
	ResultStatus Program(RawFlashAddress address, std::span<const uint8> data) override {
		if (partition == nullptr) {
			return ResultStatus::noInit;
		}

		RawFlashGeometry geometry = GetGeometry();
		ResultStatus status = CheckRange(geometry, address, data.size());
		if (status != ResultStatus::ok) {
			return status;
		}

		if (address.unit % geometry.writeUnit != 0 || data.size() % geometry.writeUnit != 0) {
			return ResultStatus::invalidParameter;
		}

		if (address.unit % geometry.programSize + data.size() > geometry.programSize) {
			return ResultStatus::invalidParameter;
		}

		if (data.empty()) {
			return ResultStatus::ok;
		}

		return ToResultStatus(esp_partition_write(partition, address.unit, data.data(), data.size()));
	}


	// Erases the 4096-byte sector at address. address must be the first byte of a sector, and the call blocks until the sector is erased.
	ResultStatus Erase(RawFlashAddress address) override {
		if (partition == nullptr) {
			return ResultStatus::noInit;
		}

		RawFlashGeometry geometry = GetGeometry();
		ResultStatus status = CheckRange(geometry, address, geometry.eraseSize);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (address.unit % geometry.eraseSize != 0) {
			return ResultStatus::invalidParameter;
		}

		return ToResultStatus(esp_partition_erase_range(partition, address.unit, geometry.eraseSize));
	}


	// Erases the whole partition. It blocks for the sum of the sector erases, and cannot be stopped once it starts.
	ResultStatus EraseAll() override {
		if (partition == nullptr) {
			return ResultStatus::noInit;
		}

		return ToResultStatus(esp_partition_erase_range(partition, 0, partition->size));
	}


	// Always false: Program and Erase return after the write or the erase is done.
	bool IsBusy() override {
		return false;
	}


	// Always ok once initialised, since the operations have ended when they return. The timeout is not used.
	ResultStatus WaitReady(uint32) override {
		if (partition == nullptr) {
			return ResultStatus::noInit;
		}

		return ResultStatus::ok;
	}


private:
	// Maps an ESP-IDF error to the status of the contract. ESP_ERR_FLASH_NO_RESPONSE is the same code as ESP_ERR_INVALID_RESPONSE in
	// ESP-IDF (components/hal/include/hal/esp_flash_err.h:29).
	static ResultStatus ToResultStatus(esp_err_t error) {
		if (error == ESP_OK) {
			return ResultStatus::ok;
		}

		if (error == ESP_ERR_NOT_ALLOWED) {
			return ResultStatus::accessError;
		}

		if (error == ESP_ERR_NOT_SUPPORTED) {
			return ResultStatus::notSupported;
		}

		if (error == ESP_ERR_NO_MEM) {
			return ResultStatus::outOfMemory;
		}

		if (error == ESP_ERR_INVALID_ARG || error == ESP_ERR_INVALID_SIZE) {
			return ResultStatus::invalidParameter;
		}

		if (error == ESP_ERR_FLASH_NO_RESPONSE) {
			return ResultStatus::notExist;
		}

		return ResultStatus::error;
	}
};
