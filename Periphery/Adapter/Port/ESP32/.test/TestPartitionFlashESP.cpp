#include <Adapter/Port/ESP32/Common/PartitionFlashESP.h>
#include <Drivers/Memory/BlockDevice/RawFlashBlockDevice.h>
#include <Utilities/Database/KeyValueStore/KeyValueStore.h>
#include <Utilities/Database/RingStore/RingStore.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <span>
#include <vector>


// Host tests for PartitionFlashESP over the ESP-IDF partition shim (shim/esp_partition.h) and the flash shim (shim/esp_flash.h). The flash
// is a RAM array: erase sets 0xFF, a program ANDs, and the checks of partition_target.c and esp_flash_api.c are modelled. The table holds an
// application partition, plain and encrypted data partitions, a read-only one, a partition that is not a whole number of sectors, and an
// empty one. The forced result of the model makes the next IDF call return a chosen error, so each row of the status table is checked.


namespace {


int failureCount = 0;


void ExpectTrue(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestPartitionFlashESP.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectStatus(ResultStatus actual, ResultStatus expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestPartitionFlashESP.cpp:%d: %s is %d, expected %d\n", line, expression, static_cast<int>(actual),
			static_cast<int>(expected));
	}
}


#define PARTITION_TRUE(condition) ExpectTrue((condition), #condition, __LINE__)
#define PARTITION_STATUS(actual, expected) ExpectStatus((actual), (expected), #actual, __LINE__)


constexpr uint32 flashBytes = 0x400000U;
constexpr uint32 factoryAddress = 0x010000U;
constexpr uint32 factoryBytes = 0x100000U;
constexpr uint32 storageAddress = 0x110000U;
constexpr uint32 storageBytes = 0x010000U;
constexpr uint32 tinyAddress = 0x120000U;
constexpr uint32 tinyBytes = 0x006100U;
constexpr uint32 readOnlyAddress = 0x130000U;
constexpr uint32 secretAddress = 0x140000U;
constexpr uint32 emptyAddress = 0x150000U;
constexpr uint8 storageSubtype = 0x40U;


// Adds one entry to the table of the model. The flash chip is the default one, as the ESP-IDF table gives it.
void AddPartition(const char* label, esp_partition_type_t type, uint8 subtype, uint32 address, uint32 size, bool encrypted, bool readonly) {
	esp_partition_t entry {};
	entry.flash_chip = esp_flash_default_chip;
	entry.type = type;
	entry.subtype = static_cast<esp_partition_subtype_t>(subtype);
	entry.address = address;
	entry.size = size;
	entry.erase_size = 4096U;
	std::snprintf(entry.label, sizeof(entry.label), "%s", label);
	entry.encrypted = encrypted;
	entry.readonly = readonly;
	espPartitionTable.push_back(entry);
}


// A fresh flash and table for each test: an application partition, a plain and an encrypted data partition, a read-only one, a data
// partition of 0x6100 bytes (not a whole sector), and an empty data partition.
void ResetModel() {
	espFlashModel.Reset(flashBytes);
	espPartitionTable.clear();
	AddPartition("factory", ESP_PARTITION_TYPE_APP, 0x00U, factoryAddress, factoryBytes, false, false);
	AddPartition("storage", ESP_PARTITION_TYPE_DATA, storageSubtype, storageAddress, storageBytes, false, false);
	AddPartition("tiny", ESP_PARTITION_TYPE_DATA, storageSubtype, tinyAddress, tinyBytes, false, false);
	AddPartition("readonly", ESP_PARTITION_TYPE_DATA, storageSubtype, readOnlyAddress, storageBytes, false, true);
	AddPartition("secret", ESP_PARTITION_TYPE_DATA, storageSubtype, secretAddress, storageBytes, true, false);
	AddPartition("empty", ESP_PARTITION_TYPE_DATA, storageSubtype, emptyAddress, 0U, false, false);
}


// The test record of the ring store: standard layout and trivially copyable.
struct Record {
	uint64 time;
	uint32 value;
	uint32 padding;
};


void TestInitFindsADataPartition() {
	ResetModel();

	PartitionFlashESP flash;
	PARTITION_STATUS(flash.Init("storage"), ResultStatus::ok);
	PARTITION_TRUE(flash.GetGeometry().capacity == storageBytes);

	PartitionFlashESP secret;
	PARTITION_STATUS(secret.Init("secret"), ResultStatus::ok);
	PARTITION_TRUE(secret.GetGeometry().capacity == storageBytes);
}


void TestInitRefuses() {
	ResetModel();

	PartitionFlashESP flash;
	PARTITION_STATUS(flash.Init(nullptr), ResultStatus::invalidParameter);
	PARTITION_STATUS(flash.Init("missing"), ResultStatus::notExist);
	PARTITION_STATUS(flash.Init("factory"), ResultStatus::notExist);
	PARTITION_STATUS(flash.Init("tiny"), ResultStatus::invalidParameter);
	PARTITION_STATUS(flash.Init("empty"), ResultStatus::invalidParameter);
	PARTITION_TRUE(flash.GetGeometry().capacity == 0);

	PARTITION_STATUS(flash.Init("storage"), ResultStatus::ok);
	PARTITION_STATUS(flash.Init("tiny"), ResultStatus::invalidParameter);
	PARTITION_TRUE(flash.GetGeometry().capacity == 0);
	PARTITION_STATUS(flash.Erase(RawFlashAddress{0, 0}), ResultStatus::noInit);
}


void TestGeometryPlain() {
	ResetModel();

	PartitionFlashESP flash;
	PARTITION_STATUS(flash.Init("storage"), ResultStatus::ok);

	RawFlashGeometry geometry = flash.GetGeometry();
	PARTITION_TRUE(geometry.capacity == storageBytes);
	PARTITION_TRUE(geometry.addressUnit == 1U);
	PARTITION_TRUE(geometry.programSize == 256U);
	PARTITION_TRUE(geometry.eraseSize == 4096U);
	PARTITION_TRUE(geometry.dieCount == 1U);
	PARTITION_TRUE(geometry.writeUnit == 1U);
	PARTITION_TRUE(geometry.rewrite == RewriteRule::clearBits);
	PARTITION_TRUE(!flash.IsEncrypted());
	PARTITION_TRUE(!flash.IsReadOnly());
}


void TestGeometryEncrypted() {
	ResetModel();

	PartitionFlashESP flash;
	PARTITION_STATUS(flash.Init("secret"), ResultStatus::ok);

	RawFlashGeometry geometry = flash.GetGeometry();
	PARTITION_TRUE(geometry.capacity == storageBytes);
	PARTITION_TRUE(geometry.programSize == 256U);
	PARTITION_TRUE(geometry.eraseSize == 4096U);
	PARTITION_TRUE(geometry.writeUnit == 16U);
	PARTITION_TRUE(geometry.rewrite == RewriteRule::once);
	PARTITION_TRUE(flash.IsEncrypted());
	PARTITION_TRUE(!flash.IsReadOnly());
}


void TestReadProgramErase() {
	ResetModel();

	PartitionFlashESP flash;
	PARTITION_STATUS(flash.Init("storage"), ResultStatus::ok);

	const std::array<uint8, 4> pattern {0x12, 0x34, 0x56, 0x78};
	std::array<uint8, 4> readBack {};
	PARTITION_STATUS(flash.Program(RawFlashAddress{0, 0}, std::span<const uint8>(pattern)), ResultStatus::ok);
	PARTITION_STATUS(flash.Read(RawFlashAddress{0, 0}, std::span<uint8>(readBack)), ResultStatus::ok);
	PARTITION_TRUE(readBack == pattern);

	PARTITION_STATUS(flash.Erase(RawFlashAddress{0, 0}), ResultStatus::ok);
	PARTITION_STATUS(flash.Read(RawFlashAddress{0, 0}, std::span<uint8>(readBack)), ResultStatus::ok);
	PARTITION_TRUE(readBack == (std::array<uint8, 4> {0xFF, 0xFF, 0xFF, 0xFF}));

	const std::array<uint8, 1> last {0x5A};
	std::array<uint8, 1> lastRead {};
	PARTITION_STATUS(flash.Program(RawFlashAddress{storageBytes - 1U, 0}, std::span<const uint8>(last)), ResultStatus::ok);
	PARTITION_STATUS(flash.Read(RawFlashAddress{storageBytes - 1U, 0}, std::span<uint8>(lastRead)), ResultStatus::ok);
	PARTITION_TRUE(lastRead[0] == 0x5A);

	PARTITION_STATUS(flash.Read(RawFlashAddress{storageBytes, 0}, std::span<uint8>(lastRead)), ResultStatus::outOfRange);
	PARTITION_STATUS(flash.Program(RawFlashAddress{storageBytes, 0}, std::span<const uint8>(last)), ResultStatus::outOfRange);
	PARTITION_STATUS(flash.Erase(RawFlashAddress{storageBytes, 0}), ResultStatus::outOfRange);

	std::array<uint8, 16> wide {};
	PARTITION_STATUS(flash.Read(RawFlashAddress{storageBytes - 8U, 0}, std::span<uint8>(wide)), ResultStatus::outOfRange);

	uint32 readsBefore = espFlashModel.readCalls;
	uint32 programsBefore = espFlashModel.programCalls;
	uint32 erasesBefore = espFlashModel.eraseCalls;
	PARTITION_STATUS(flash.Read(RawFlashAddress{0, 1}, std::span<uint8>(lastRead)), ResultStatus::invalidParameter);
	PARTITION_STATUS(flash.Program(RawFlashAddress{0, 1}, std::span<const uint8>(last)), ResultStatus::invalidParameter);
	PARTITION_STATUS(flash.Erase(RawFlashAddress{0, 1}), ResultStatus::invalidParameter);
	PARTITION_TRUE(espFlashModel.readCalls == readsBefore);
	PARTITION_TRUE(espFlashModel.programCalls == programsBefore);
	PARTITION_TRUE(espFlashModel.eraseCalls == erasesBefore);

	PARTITION_STATUS(flash.Erase(RawFlashAddress{0x1000U, 0}), ResultStatus::ok);
	erasesBefore = espFlashModel.eraseCalls;
	PARTITION_STATUS(flash.Erase(RawFlashAddress{0x800U, 0}), ResultStatus::invalidParameter);
	PARTITION_TRUE(espFlashModel.eraseCalls == erasesBefore);
}


// EraseAll erases every sector of the partition and nothing outside it: the first and the last byte are erased, and the bytes of the
// partitions on either side keep their values.
void TestEraseAllErasesOnlyThePartition() {
	ResetModel();

	PartitionFlashESP flash;
	PARTITION_STATUS(flash.Init("storage"), ResultStatus::ok);

	const std::array<uint8, 1> marker {0x00};
	PARTITION_STATUS(flash.Program(RawFlashAddress{0, 0}, std::span<const uint8>(marker)), ResultStatus::ok);
	PARTITION_STATUS(flash.Program(RawFlashAddress{storageBytes - 1U, 0}, std::span<const uint8>(marker)), ResultStatus::ok);

	espFlashModel.memory[factoryAddress + factoryBytes - 1U] = 0x3CU;
	espFlashModel.memory[tinyAddress] = 0x3CU;

	PARTITION_STATUS(flash.EraseAll(), ResultStatus::ok);

	std::vector<uint8> whole(storageBytes, 0x00);
	PARTITION_STATUS(flash.Read(RawFlashAddress{0, 0}, std::span<uint8>(whole)), ResultStatus::ok);
	bool allErased = true;
	for (uint8 byte : whole) {
		if (byte != 0xFF) {
			allErased = false;
		}
	}
	PARTITION_TRUE(allErased);
	PARTITION_TRUE(espFlashModel.memory[factoryAddress + factoryBytes - 1U] == 0x3CU);
	PARTITION_TRUE(espFlashModel.memory[tinyAddress] == 0x3CU);
}


void TestProgramStaysInItsUnit() {
	ResetModel();

	PartitionFlashESP flash;
	PARTITION_STATUS(flash.Init("storage"), ResultStatus::ok);
	PARTITION_STATUS(flash.Erase(RawFlashAddress{0, 0}), ResultStatus::ok);

	const std::array<uint8, 32> bytes {};
	uint32 programsBefore = espFlashModel.programCalls;
	PARTITION_STATUS(flash.Program(RawFlashAddress{0xF0U, 0}, std::span<const uint8>(bytes)), ResultStatus::invalidParameter);
	PARTITION_TRUE(espFlashModel.programCalls == programsBefore);

	const std::array<uint8, 16> edge {};
	PARTITION_STATUS(flash.Program(RawFlashAddress{0xF0U, 0}, std::span<const uint8>(edge)), ResultStatus::ok);
	PARTITION_STATUS(flash.Program(RawFlashAddress{0x100U, 0}, std::span<const uint8>(bytes)), ResultStatus::ok);
}


void TestEncryptedWriteUnit() {
	ResetModel();

	PartitionFlashESP flash;
	PARTITION_STATUS(flash.Init("secret"), ResultStatus::ok);
	PARTITION_STATUS(flash.Erase(RawFlashAddress{0, 0}), ResultStatus::ok);

	const std::array<uint8, 8> eight {0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08};
	uint32 programsBefore = espFlashModel.programCalls;
	PARTITION_STATUS(flash.Program(RawFlashAddress{0, 0}, std::span<const uint8>(eight)), ResultStatus::invalidParameter);
	PARTITION_TRUE(espFlashModel.programCalls == programsBefore);

	const std::array<uint8, 16> sixteen {0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1A, 0x1B, 0x1C, 0x1D, 0x1E, 0x1F, 0x20};
	PARTITION_STATUS(flash.Program(RawFlashAddress{8, 0}, std::span<const uint8>(sixteen)), ResultStatus::invalidParameter);
	PARTITION_TRUE(espFlashModel.programCalls == programsBefore);

	const std::array<uint8, 32> thirtyTwo {};
	PARTITION_STATUS(flash.Program(RawFlashAddress{0xF0U, 0}, std::span<const uint8>(thirtyTwo)), ResultStatus::invalidParameter);
	PARTITION_TRUE(espFlashModel.programCalls == programsBefore);

	PARTITION_STATUS(flash.Program(RawFlashAddress{0, 0}, std::span<const uint8>(sixteen)), ResultStatus::ok);
	std::array<uint8, 16> readBack {};
	PARTITION_STATUS(flash.Read(RawFlashAddress{0, 0}, std::span<uint8>(readBack)), ResultStatus::ok);
	PARTITION_TRUE(readBack == sixteen);
}


void TestReadOnlyPartition() {
	ResetModel();

	PartitionFlashESP flash;
	PARTITION_STATUS(flash.Init("readonly"), ResultStatus::ok);
	PARTITION_TRUE(flash.IsReadOnly());

	const std::array<uint8, 4> bytes {0x00, 0x00, 0x00, 0x00};
	PARTITION_STATUS(flash.Program(RawFlashAddress{0, 0}, std::span<const uint8>(bytes)), ResultStatus::accessError);
	PARTITION_STATUS(flash.Erase(RawFlashAddress{0, 0}), ResultStatus::accessError);
	PARTITION_STATUS(flash.EraseAll(), ResultStatus::accessError);

	RawFlashBlockDevice::Config config;
	config.blockSize = 4096U;
	RawFlashBlockDevice disk(flash, config);
	PARTITION_STATUS(disk.Attach(), ResultStatus::ok);

	const std::array<uint8, 4096> block {};
	PARTITION_STATUS(disk.Write(0, std::span<const uint8>(block)), ResultStatus::readOnly);
}


// Each row of the status table: the ESP-IDF error the model returns, and the status the wrapper must return for it.
struct MappingRow {
	esp_err_t error;
	ResultStatus status;
};


void TestErrorMapping() {
	ResetModel();

	PartitionFlashESP flash;
	PARTITION_STATUS(flash.Init("storage"), ResultStatus::ok);

	const std::array<MappingRow, 8> rows {
		MappingRow{ESP_OK, ResultStatus::ok},
		MappingRow{ESP_ERR_NOT_ALLOWED, ResultStatus::accessError},
		MappingRow{ESP_ERR_NOT_SUPPORTED, ResultStatus::notSupported},
		MappingRow{ESP_ERR_NO_MEM, ResultStatus::outOfMemory},
		MappingRow{ESP_ERR_INVALID_ARG, ResultStatus::invalidParameter},
		MappingRow{ESP_ERR_INVALID_SIZE, ResultStatus::invalidParameter},
		MappingRow{ESP_ERR_FLASH_NO_RESPONSE, ResultStatus::notExist},
		MappingRow{ESP_FAIL, ResultStatus::error}
	};

	const std::array<uint8, 1> one {0x00};
	std::array<uint8, 1> readBack {};
	for (const MappingRow& row : rows) {
		espFlashModel.forceNext = true;
		espFlashModel.forcedError = row.error;
		PARTITION_STATUS(flash.Read(RawFlashAddress{0, 0}, std::span<uint8>(readBack)), row.status);

		espFlashModel.forceNext = true;
		espFlashModel.forcedError = row.error;
		PARTITION_STATUS(flash.Program(RawFlashAddress{0, 0}, std::span<const uint8>(one)), row.status);

		espFlashModel.forceNext = true;
		espFlashModel.forcedError = row.error;
		PARTITION_STATUS(flash.Erase(RawFlashAddress{0, 0}), row.status);

		espFlashModel.forceNext = true;
		espFlashModel.forcedError = row.error;
		PARTITION_STATUS(flash.EraseAll(), row.status);

		espFlashModel.forceNext = true;
		espFlashModel.forcedError = row.error;
		RawFlashIdentity identity;
		PARTITION_STATUS(flash.Identify(identity), row.status);
	}

	PARTITION_TRUE(!espFlashModel.forceNext);
}


void TestIdentify() {
	ResetModel();

	PartitionFlashESP flash;
	PARTITION_STATUS(flash.Init("storage"), ResultStatus::ok);

	espFlashModel.readId = 0xEF4016U;
	RawFlashIdentity identity;
	PARTITION_STATUS(flash.Identify(identity), ResultStatus::ok);
	PARTITION_TRUE(identity.manufacturer == 0xEFU);
	PARTITION_TRUE(identity.memoryType == 0x40U);
	PARTITION_TRUE(identity.capacityCode == 0x16U);
	PARTITION_TRUE(!identity.sfdpPresent);

	RawFlashBlockDevice::Config config;
	config.blockSize = 4096U;
	RawFlashBlockDevice disk(flash, config);
	PARTITION_STATUS(disk.Attach(), ResultStatus::ok);
	PARTITION_STATUS(disk.IsPresent(), ResultStatus::ok);

	espFlashModel.forceNext = true;
	espFlashModel.forcedError = ESP_ERR_FLASH_NO_RESPONSE;
	PARTITION_STATUS(flash.Identify(identity), ResultStatus::notExist);

	espFlashModel.forceNext = true;
	espFlashModel.forcedError = ESP_ERR_FLASH_NO_RESPONSE;
	PARTITION_STATUS(disk.IsPresent(), ResultStatus::notExist);
}


void TestCallsBeforeInit() {
	ResetModel();

	PartitionFlashESP flash;
	PARTITION_TRUE(flash.GetGeometry().capacity == 0);
	PARTITION_TRUE(!flash.IsEncrypted());
	PARTITION_TRUE(!flash.IsReadOnly());
	PARTITION_TRUE(!flash.IsBusy());

	const std::array<uint8, 4> bytes {};
	std::array<uint8, 4> readBack {};
	RawFlashIdentity identity;
	PARTITION_STATUS(flash.Read(RawFlashAddress{0, 0}, std::span<uint8>(readBack)), ResultStatus::noInit);
	PARTITION_STATUS(flash.Program(RawFlashAddress{0, 0}, std::span<const uint8>(bytes)), ResultStatus::noInit);
	PARTITION_STATUS(flash.Erase(RawFlashAddress{0, 0}), ResultStatus::noInit);
	PARTITION_STATUS(flash.EraseAll(), ResultStatus::noInit);
	PARTITION_STATUS(flash.Identify(identity), ResultStatus::noInit);
	PARTITION_STATUS(flash.WaitReady(0), ResultStatus::noInit);
	PARTITION_TRUE(espFlashModel.readCalls == 0);
	PARTITION_TRUE(espFlashModel.programCalls == 0);
	PARTITION_TRUE(espFlashModel.eraseCalls == 0);
	PARTITION_TRUE(espFlashModel.readIdCalls == 0);

	PARTITION_STATUS(flash.Init("storage"), ResultStatus::ok);
	PARTITION_STATUS(flash.WaitReady(0), ResultStatus::ok);
	PARTITION_TRUE(!flash.IsBusy());
}


void TestKeyValueStoreOnPartition() {
	ResetModel();

	const std::array<uint8, 4> payload {0xDE, 0xAD, 0xBE, 0xEF};
	const std::array<const char*, 2> labels {"storage", "secret"};
	for (const char* label : labels) {
		PartitionFlashESP flash;
		PARTITION_STATUS(flash.Init(label), ResultStatus::ok);

		KeyValueStore<64> store;
		PARTITION_STATUS(store.Init(flash), ResultStatus::ok);
		PARTITION_STATUS(store.Write(7, std::span<const uint8>(payload)), ResultStatus::ok);

		PartitionFlashESP reopenedFlash;
		PARTITION_STATUS(reopenedFlash.Init(label), ResultStatus::ok);
		KeyValueStore<64> reopened;
		PARTITION_STATUS(reopened.Init(reopenedFlash), ResultStatus::ok);
		std::array<uint8, 4> readBack {};
		uint32 length = 0;
		PARTITION_STATUS(reopened.Read(7, std::span<uint8>(readBack), length), ResultStatus::ok);
		PARTITION_TRUE(length == 4U);
		PARTITION_TRUE(readBack == payload);
	}
}


void TestRingStoreNeedsAPlainPartition() {
	ResetModel();

	PartitionFlashESP plain;
	PARTITION_STATUS(plain.Init("storage"), ResultStatus::ok);
	RingStore::Store<Record> plainStore(plain, RingStore::Region{0, 4});
	PARTITION_STATUS(plainStore.Format(), ResultStatus::ok);
	PARTITION_STATUS(plainStore.Mount(), ResultStatus::ok);

	PartitionFlashESP encrypted;
	PARTITION_STATUS(encrypted.Init("secret"), ResultStatus::ok);
	RingStore::Store<Record> encryptedStore(encrypted, RingStore::Region{0, 4});
	PARTITION_STATUS(encryptedStore.Format(), ResultStatus::notSupported);
	PARTITION_STATUS(encryptedStore.Mount(), ResultStatus::notSupported);
}


} // namespace


int main() {
	TestInitFindsADataPartition();
	TestInitRefuses();
	TestGeometryPlain();
	TestGeometryEncrypted();
	TestReadProgramErase();
	TestProgramStaysInItsUnit();
	TestEncryptedWriteUnit();
	TestEraseAllErasesOnlyThePartition();
	TestReadOnlyPartition();
	TestErrorMapping();
	TestIdentify();
	TestCallsBeforeInit();
	TestKeyValueStoreOnPartition();
	TestRingStoreNeedsAPlainPartition();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestPartitionFlashESP: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestPartitionFlashESP: all checks passed\n");
	return 0;
}
