#include <VHAL.h>
#include <esp_bt.h>
#include <esp_random.h>
#include <nvs_flash.h>
#include <nimble/nimble_port.h>
#include <nimble/nimble_port_freertos.h>
#include <host/ble_att.h>
#include <host/ble_gap.h>
#include <host/ble_gatt.h>
#include <host/ble_hs.h>
#include <host/ble_hs_adv.h>
#include <host/ble_hs_id.h>
#include <host/ble_hs_mbuf.h>
#include <host/ble_sm.h>
#include <host/ble_store.h>
#include <os/os_mbuf.h>
#include <services/gap/ble_svc_gap.h>
#include <services/gatt/ble_svc_gatt.h>
#include <Adapter/Port/ESP32/Common/BLEAdapterESP.h>
#include <cstdio>
#include <cstring>
#include <deque>
#include <vector>


// Host tests of descriptors, constant values and the table checks of the ESP32 BLE adapter, against the NimBLE stand-ins in shim/.
// The stand-ins record the table that ble_gatts_add_svcs() registers, and the tests call the access callbacks of that table the
// way a remote peer's read and write reach them.


namespace {


// Read-only bytes in flash. The adapter keeps the pointer, so the array lives for the whole program.
const uint8 flashSerial[4] = { 0x12, 0x34, 0x56, 0x78 };
constexpr uint16 flashSerialSize = static_cast<uint16>(sizeof(flashSerial));
constexpr uint16 writtenSize = 3;


int failureCount = 0;


void ExpectTrue(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestBLEDescriptors.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define BLE_TRUE(condition) ExpectTrue((condition), #condition, __LINE__)


void ResetStub() {
	espStubCallLog.clear();
	espStubFailCall.clear();
	bleStubControllerUp = false;
	bleStubStopCalled = false;
	bleStubHostTask = nullptr;
	bleStubSyncOnStart = true;
	bleStubCharacteristics.clear();
	bleStubDescriptors.clear();
	System::tickLow = 0;
	System::rtosDelayMsHandle = nullptr;
}


// The teardown waits for the host task to leave nimble_port_run(). The wait runs the host task, so the wait really waits.
void InstallExitOnWait() {
	System::rtosDelayMsHandle = [](uint32 delay) -> bool {
		if (!bleStubStopCalled) {
			System::tickLow = System::tickLow + delay;
			return true;
		}

		EspStubLog("wait");
		System::tickLow = System::tickLow + delay;
		if (bleStubHostTask != nullptr) {
			TaskFunction_t task = bleStubHostTask;
			task(nullptr);
		}

		return true;
	};
}


// The 16-bit value of a UUID that the table holds. The tests use only short UUIDs, and NimBLE reads them the same way: ble_uuid_t
// is the first member of ble_uuid16_t, not a base class.
uint16 ShortUuid(const ble_uuid_t *uuid) {
	return reinterpret_cast<const ble_uuid16_t *>(uuid)->value;
}


// A remote read of a descriptor: the access callback fills the reply packet.
int RemoteReadDescriptor(const BleStubDescriptor& record, os_mbuf& reply) {
	ble_gatt_access_ctxt context = {};
	context.op = BLE_GATT_ACCESS_OP_READ_DSC;
	context.om = &reply;
	return record.accessCb(0, 0, &context, record.arg);
}


// A remote write of a descriptor: the packet carries the bytes the peer wrote. The stand-in frees the packet, as NimBLE does.
int RemoteWriteDescriptor(const BleStubDescriptor& record, const uint8 *data, uint16 size, uint16 connection) {
	os_mbuf *packet = ble_hs_mbuf_from_flat(data, size);
	ble_gatt_access_ctxt context = {};
	context.op = BLE_GATT_ACCESS_OP_WRITE_DSC;
	context.om = packet;
	int status = record.accessCb(connection, 0, &context, record.arg);
	delete packet;
	return status;
}


// A remote read of a characteristic, as NimBLE delivers it.
int RemoteReadCharacteristic(const BleStubCharacteristic& record, os_mbuf& reply) {
	ble_gatt_access_ctxt context = {};
	context.op = BLE_GATT_ACCESS_OP_READ_CHR;
	context.om = &reply;
	return record.accessCb(0, 0, &context, record.arg);
}


// A table that holds a 0x2901 user description is registered with the descriptor. A remote read gets the value, and a remote
// write to the writable descriptor stores it and runs onWrite. Adding the same descriptor twice registers it once.
void TestUserDescriptionIsRegisteredAndServed() {
	ResetStub();
	InstallExitOnWait();
	BLEAdapterESP ble;

	BLEAdapter::Service service(BLEAdapter::Uuid(0x180A));
	BLEAdapter::CharacteristicStatic<8> name(BLEAdapter::Uuid(0x2A29), { .read = true });
	uint8 descriptionStorage[16] = {};
	BLEAdapter::Descriptor description(BLEAdapter::Uuid(0x2901), { .read = true, .write = true }, descriptionStorage, sizeof(descriptionStorage));

	int writeCount = 0;
	BLEAdapter::ConnectionHandle writeConnection = 0;
	description.onWrite = [&writeCount, &writeConnection](BLEAdapter::ConnectionHandle connection) {
		writeCount++;
		writeConnection = connection;
	};

	name.AddDescriptor(description);
	name.AddDescriptor(description);
	service.AddCharacteristic(name);
	BLE_TRUE(ble.AddService(service) == ResultStatus::ok);
	BLE_TRUE(ble.SetParameters(BLEAdapter::Parameters()) == ResultStatus::ok);

	BLE_TRUE(bleStubDescriptors.size() == 1);
	if (bleStubDescriptors.size() == 1) {
		const BleStubDescriptor& record = bleStubDescriptors[0];
		BLE_TRUE(ShortUuid(record.uuid) == 0x2901);
		BLE_TRUE(record.attFlags == (BLE_ATT_F_READ | BLE_ATT_F_WRITE));
		BLE_TRUE(record.arg == &description);
		BLE_TRUE(record.characteristic->arg == &name);

		const uint8 text[4] = { 'T', 'e', 'm', 'p' };
		BLE_TRUE(description.SetValue(text, sizeof(text)) == ResultStatus::ok);

		os_mbuf reply;
		BLE_TRUE(RemoteReadDescriptor(record, reply) == 0);
		BLE_TRUE(reply.bytes == std::vector<uint8_t>(text, text + sizeof(text)));

		const uint8 written[3] = { 1, 2, 3 };
		BLE_TRUE(RemoteWriteDescriptor(record, written, sizeof(written), 7) == 0);
		BLE_TRUE(description.GetLength() == writtenSize);
		BLE_TRUE(std::memcmp(description.GetValue(), written, sizeof(written)) == 0);
		BLE_TRUE(writeCount == 1);
		BLE_TRUE(writeConnection == 7);

		// A write longer than the capacity is refused with the ATT length error, and nothing is stored or called.
		uint8 tooLong[17] = {};
		BLE_TRUE(RemoteWriteDescriptor(record, tooLong, sizeof(tooLong), 7) == BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN);
		BLE_TRUE(description.GetLength() == writtenSize);
		BLE_TRUE(writeCount == 1);
	}

	BLE_TRUE(ble.Deinitialization() == ResultStatus::ok);
}


// The stack owns the Client Characteristic Configuration descriptor, so a table that holds 0x2902 is refused before the radio starts.
void TestClientCharacteristicConfigurationIsRefused() {
	ResetStub();
	InstallExitOnWait();
	BLEAdapterESP ble;

	BLEAdapter::Service service(BLEAdapter::Uuid(0x180F));
	BLEAdapter::CharacteristicStatic<1> level(BLEAdapter::Uuid(0x2A19), { .read = true, .notify = true });
	uint8 cccdStorage[2] = {};
	BLEAdapter::Descriptor cccd(BLEAdapter::Uuid(0x2902), { .read = true, .write = true }, cccdStorage, sizeof(cccdStorage));

	level.AddDescriptor(cccd);
	service.AddCharacteristic(level);
	BLE_TRUE(ble.AddService(service) == ResultStatus::ok);
	BLE_TRUE(ble.SetParameters(BLEAdapter::Parameters()) == ResultStatus::invalidParameter);
	BLE_TRUE(!ble.IsStarted());
	BLE_TRUE(espStubCallLog.empty());
	BLE_TRUE(!bleStubControllerUp);
}


// A characteristic with a constant value reads the flash bytes, has no storage, and refuses SetValue() and Set() with notSupported.
// Its remote read returns the flash bytes, and its characteristic has no write flag.
void TestConstantCharacteristicReadsFlashBytes() {
	ResetStub();
	InstallExitOnWait();
	BLEAdapterESP ble;

	BLEAdapter::Service service(BLEAdapter::Uuid(0x180A));
	BLEAdapter::Characteristic serial(BLEAdapter::Uuid(0x2A25), { .read = true }, flashSerial, sizeof(flashSerial));
	service.AddCharacteristic(serial);
	BLE_TRUE(ble.AddService(service) == ResultStatus::ok);
	BLE_TRUE(ble.SetParameters(BLEAdapter::Parameters()) == ResultStatus::ok);

	BLE_TRUE(serial.IsConstant());
	BLE_TRUE(serial.GetValue() == flashSerial);
	BLE_TRUE(serial.GetLength() == flashSerialSize);
	BLE_TRUE(serial.GetCapacity() == flashSerialSize);
	BLE_TRUE(serial.GetStorage() == nullptr);
	BLE_TRUE(serial.SetValue(flashSerial, 1) == ResultStatus::notSupported);
	BLE_TRUE(serial.Set<uint8>(9) == ResultStatus::notSupported);
	BLE_TRUE(serial.GetLength() == flashSerialSize);

	BLE_TRUE(bleStubCharacteristics.size() == 1);
	if (bleStubCharacteristics.size() == 1) {
		const BleStubCharacteristic& record = bleStubCharacteristics[0];
		BLE_TRUE(ShortUuid(record.uuid) == 0x2A25);
		BLE_TRUE((record.flags & BLE_GATT_CHR_F_WRITE) == 0);
		BLE_TRUE((record.flags & BLE_GATT_CHR_F_WRITE_NO_RSP) == 0);
		BLE_TRUE((record.flags & BLE_GATT_CHR_F_READ) != 0);

		os_mbuf reply;
		BLE_TRUE(RemoteReadCharacteristic(record, reply) == 0);
		BLE_TRUE(reply.bytes == std::vector<uint8_t>(flashSerial, flashSerial + sizeof(flashSerial)));
	}

	BLE_TRUE(ble.Deinitialization() == ResultStatus::ok);
}


// Starts an adapter with one characteristic in one service, and returns the status of SetParameters().
ResultStatus StartWithCharacteristic(BLEAdapter::Characteristic& characteristic) {
	BLEAdapterESP ble;
	BLEAdapter::Service service(BLEAdapter::Uuid(0x180A));
	service.AddCharacteristic(characteristic);
	ble.AddService(service);
	return ble.SetParameters(BLEAdapter::Parameters());
}


// Returns the status of SetParameters() for a table with one descriptor on a characteristic.
ResultStatus StartWithDescriptor(BLEAdapter::Descriptor& descriptor) {
	BLEAdapterESP ble;
	BLEAdapter::Service service(BLEAdapter::Uuid(0x180A));
	BLEAdapter::CharacteristicStatic<1> carrier(BLEAdapter::Uuid(0x2A25), { .read = true });
	carrier.AddDescriptor(descriptor);
	service.AddCharacteristic(carrier);
	ble.AddService(service);
	return ble.SetParameters(BLEAdapter::Parameters());
}


// A read-only value cannot take the write properties: a table with one is refused before the radio starts. The same holds for a
// constant descriptor with write permission. Each refusal leaves nothing started.
void TestConstantWriteRefusals() {
	ResetStub();
	InstallExitOnWait();

	BLEAdapter::Characteristic writable(BLEAdapter::Uuid(0x2A25), { .read = true, .write = true }, flashSerial, sizeof(flashSerial));
	BLE_TRUE(StartWithCharacteristic(writable) == ResultStatus::invalidParameter);
	BLE_TRUE(espStubCallLog.empty());
	BLE_TRUE(!bleStubControllerUp);

	ResetStub();
	BLEAdapter::Characteristic writableWithoutResponse(BLEAdapter::Uuid(0x2A25), { .read = true, .writeWithoutResponse = true }, flashSerial, sizeof(flashSerial));
	BLE_TRUE(StartWithCharacteristic(writableWithoutResponse) == ResultStatus::invalidParameter);
	BLE_TRUE(espStubCallLog.empty());
	BLE_TRUE(!bleStubControllerUp);

	ResetStub();
	BLEAdapter::Descriptor constantWritable(BLEAdapter::Uuid(0x2901), { .read = true, .write = true }, flashSerial, sizeof(flashSerial));
	BLE_TRUE(StartWithDescriptor(constantWritable) == ResultStatus::invalidParameter);
	BLE_TRUE(espStubCallLog.empty());
	BLE_TRUE(!bleStubControllerUp);
}


// A constant descriptor is served from flash too: its remote read returns the bytes, and SetValue() is refused.
void TestConstantDescriptorIsServedFromFlash() {
	ResetStub();
	InstallExitOnWait();
	BLEAdapterESP ble;

	BLEAdapter::Service service(BLEAdapter::Uuid(0x180A));
	BLEAdapter::CharacteristicStatic<1> carrier(BLEAdapter::Uuid(0x2A25), { .read = true });
	BLEAdapter::Descriptor format(BLEAdapter::Uuid(0x2904), { .read = true }, flashSerial, sizeof(flashSerial));
	carrier.AddDescriptor(format);
	service.AddCharacteristic(carrier);
	BLE_TRUE(ble.AddService(service) == ResultStatus::ok);
	BLE_TRUE(ble.SetParameters(BLEAdapter::Parameters()) == ResultStatus::ok);

	BLE_TRUE(format.IsConstant());
	BLE_TRUE(format.SetValue(flashSerial, 1) == ResultStatus::notSupported);
	BLE_TRUE(format.GetStorage() == nullptr);

	BLE_TRUE(bleStubDescriptors.size() == 1);
	if (bleStubDescriptors.size() == 1) {
		const BleStubDescriptor& record = bleStubDescriptors[0];
		BLE_TRUE(ShortUuid(record.uuid) == 0x2904);
		BLE_TRUE(record.attFlags == BLE_ATT_F_READ);

		os_mbuf reply;
		BLE_TRUE(RemoteReadDescriptor(record, reply) == 0);
		BLE_TRUE(reply.bytes == std::vector<uint8_t>(flashSerial, flashSerial + sizeof(flashSerial)));
	}

	BLE_TRUE(ble.Deinitialization() == ResultStatus::ok);
}


// A service added after Deinitialization() is served by the next start, next to the service of the first start. AddService() does
// not touch the radio, so only a started radio refuses it.
void TestServiceAddedAfterDeinitializationIsServed() {
	ResetStub();
	InstallExitOnWait();
	BLEAdapterESP ble;

	BLEAdapter::Service first(BLEAdapter::Uuid(0x180A));
	BLEAdapter::CharacteristicStatic<1> firstLevel(BLEAdapter::Uuid(0x2A29), { .read = true });
	first.AddCharacteristic(firstLevel);
	BLE_TRUE(ble.AddService(first) == ResultStatus::ok);
	BLE_TRUE(ble.SetParameters(BLEAdapter::Parameters()) == ResultStatus::ok);
	BLE_TRUE(ble.Deinitialization() == ResultStatus::ok);

	BLEAdapter::Service second(BLEAdapter::Uuid(0x180F));
	BLEAdapter::CharacteristicStatic<1> secondLevel(BLEAdapter::Uuid(0x2A19), { .read = true });
	second.AddCharacteristic(secondLevel);
	BLE_TRUE(ble.AddService(second) == ResultStatus::ok);
	BLE_TRUE(ble.SetParameters(BLEAdapter::Parameters()) == ResultStatus::ok);

	BLE_TRUE(bleStubCharacteristics.size() == 2);
	if (bleStubCharacteristics.size() == 2) {
		BLE_TRUE(ShortUuid(bleStubCharacteristics[0].uuid) == 0x2A29);
		BLE_TRUE(ShortUuid(bleStubCharacteristics[1].uuid) == 0x2A19);
	}

	BLE_TRUE(ble.Deinitialization() == ResultStatus::ok);
}


// The storage of the tests. A deque keeps each element at a fixed address while the table holds it, and it needs no move.
using CharacteristicStorage = std::deque<BLEAdapter::CharacteristicStatic<1>>;
using DescriptorStorage = std::deque<BLEAdapter::Descriptor>;


// Adds count characteristics to the service, with UUIDs from firstUuid on.
void AddCharacteristics(BLEAdapter::Service& service, CharacteristicStorage& storage, uint8 count, uint16 firstUuid) {
	for (uint8 index = 0; index < count; index++) {
		storage.emplace_back(BLEAdapter::Uuid(static_cast<uint16>(firstUuid + index)), BLEAdapter::Properties{ .read = true });
		service.AddCharacteristic(storage.back());
	}
}


// Adds count read-only descriptors to the characteristic, with UUIDs from firstUuid on. The UUID range must not reach 0x2902.
void AddDescriptors(BLEAdapter::Characteristic& characteristic, DescriptorStorage& storage, uint8 count, uint16 firstUuid) {
	for (uint8 index = 0; index < count; index++) {
		storage.emplace_back(BLEAdapter::Uuid(static_cast<uint16>(firstUuid + index)), BLEAdapter::Descriptor::Permissions{ .read = true }, flashSerial, sizeof(flashSerial));
		characteristic.AddDescriptor(storage.back());
	}
}


// Characteristics past maxCharacteristics across two services are refused by the table build. The service terminator of the first
// service must not make the second one's characteristics pass the limit.
void TestCharacteristicsOverLimitAcrossServicesAreRefused() {
	ResetStub();
	InstallExitOnWait();
	BLEAdapterESP ble;
	BLEAdapter::Service first(BLEAdapter::Uuid(0x180A));
	BLEAdapter::Service second(BLEAdapter::Uuid(0x180F));
	CharacteristicStorage characteristics;
	AddCharacteristics(first, characteristics, BLEAdapterESP::maxCharacteristics, 0x2A00);
	AddCharacteristics(second, characteristics, 1, 0x2B00);
	BLE_TRUE(ble.AddService(first) == ResultStatus::ok);
	BLE_TRUE(ble.AddService(second) == ResultStatus::ok);
	BLE_TRUE(ble.SetParameters(BLEAdapter::Parameters()) == ResultStatus::outOfRange);
}


// Exactly maxCharacteristics characteristics across two services build, and the radio starts.
void TestCharacteristicsAtLimitAcrossServicesBuild() {
	ResetStub();
	InstallExitOnWait();
	BLEAdapterESP ble;
	BLEAdapter::Service first(BLEAdapter::Uuid(0x180A));
	BLEAdapter::Service second(BLEAdapter::Uuid(0x180F));
	CharacteristicStorage characteristics;
	AddCharacteristics(first, characteristics, BLEAdapterESP::maxCharacteristics / 2, 0x2A00);
	AddCharacteristics(second, characteristics, BLEAdapterESP::maxCharacteristics / 2, 0x2B00);
	BLE_TRUE(ble.AddService(first) == ResultStatus::ok);
	BLE_TRUE(ble.AddService(second) == ResultStatus::ok);
	BLE_TRUE(ble.SetParameters(BLEAdapter::Parameters()) == ResultStatus::ok);
	BLE_TRUE(ble.Deinitialization() == ResultStatus::ok);
}


// Descriptors past maxDescriptors across characteristics are refused. The list terminator of the first characteristic must not
// make the second one's descriptors pass the limit.
void TestDescriptorsOverLimitAcrossCharacteristicsAreRefused() {
	ResetStub();
	InstallExitOnWait();
	BLEAdapterESP ble;
	BLEAdapter::Service service(BLEAdapter::Uuid(0x180A));
	CharacteristicStorage characteristics;
	DescriptorStorage descriptors;
	AddCharacteristics(service, characteristics, 2, 0x2A00);
	AddDescriptors(characteristics[0], descriptors, BLEAdapterESP::maxDescriptors, 0x2910);
	AddDescriptors(characteristics[1], descriptors, 1, 0x2B00);
	BLE_TRUE(ble.AddService(service) == ResultStatus::ok);
	BLE_TRUE(ble.SetParameters(BLEAdapter::Parameters()) == ResultStatus::outOfRange);
}


// Exactly maxDescriptors descriptors across four characteristics build, and the radio starts.
void TestDescriptorsAtLimitAcrossCharacteristicsBuild() {
	ResetStub();
	InstallExitOnWait();
	BLEAdapterESP ble;
	BLEAdapter::Service service(BLEAdapter::Uuid(0x180A));
	CharacteristicStorage characteristics;
	DescriptorStorage descriptors;
	constexpr uint8 perCharacteristic = BLEAdapterESP::maxDescriptors / 4;
	AddCharacteristics(service, characteristics, 4, 0x2A00);
	for (uint8 index = 0; index < 4; index++) {
		AddDescriptors(characteristics[index], descriptors, perCharacteristic, static_cast<uint16>(0x2910 + index * perCharacteristic));
	}
	BLE_TRUE(ble.AddService(service) == ResultStatus::ok);
	BLE_TRUE(ble.SetParameters(BLEAdapter::Parameters()) == ResultStatus::ok);
	BLE_TRUE(ble.Deinitialization() == ResultStatus::ok);
}


}


int main() {
	TestCharacteristicsOverLimitAcrossServicesAreRefused();
	TestCharacteristicsAtLimitAcrossServicesBuild();
	TestDescriptorsOverLimitAcrossCharacteristicsAreRefused();
	TestDescriptorsAtLimitAcrossCharacteristicsBuild();
	TestServiceAddedAfterDeinitializationIsServed();
	TestUserDescriptionIsRegisteredAndServed();
	TestClientCharacteristicConfigurationIsRefused();
	TestConstantCharacteristicReadsFlashBytes();
	TestConstantWriteRefusals();
	TestConstantDescriptorIsServedFromFlash();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestBLEDescriptors: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestBLEDescriptors: all checks passed\n");
	return 0;
}
