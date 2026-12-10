#include "Aci/AciSetup.h"
#include "FakeNrf8001.h"
#include <cstdio>
#include <string>
#include <vector>


// Citations of the old nRF8001 driver (`nRF8001.h`, `BLE*.h`, `utility/...`) refer to it as it was at commit d693b65, before it was removed.
//
// Host tests of the setup builder: the CRC against the check value of CRC-16/CCITT-FALSE, the blocks of one service and one
// characteristic against the bytes the old driver writes (nRF8001.h:322 to :798, base messages :34 to :73), and the refusals of
// Validate. The expected bytes are written out here; the offsets follow the old rule: each block advances the offset of its block
// type by its data length.


namespace {


int failureCount = 0;


void ExpectEqual(long long actual, long long expected, const char *expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestAciSetup.cpp:%d: %s is %lld, expected %lld\n", line, expression, actual, expected);
	}
}


void ExpectBytes(const std::vector<uint8> &actual, const std::vector<uint8> &expected, const char *expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestAciSetup.cpp:%d: %s differs (%zu bytes, expected %zu)\n", line, expression, actual.size(), expected.size());
		for (std::size_t index = 0; index < actual.size() && index < expected.size(); index++) {
			if (actual[index] != expected[index]) {
				std::fprintf(stderr, "  byte %zu: %02X, expected %02X\n", index, actual[index], expected[index]);
				break;
			}
		}
	}
}


#define SETUP_EQ(actual, expected) ExpectEqual(static_cast<long long>(actual), static_cast<long long>(expected), #actual, __LINE__)
#define SETUP_BYTES(actual, expected) ExpectBytes(actual, expected, #actual, __LINE__)


// Every message the builder sends, each one as its length byte followed by the bytes the length counts.
struct Collected {
	std::vector<std::vector<uint8>> frames;

	ResultStatus Add(const AciFrame &frame) {
		frames.push_back(std::vector<uint8>(frame.bytes, frame.bytes + frame.bytes[0] + 1));
		return ResultStatus::ok;
	}
};


BLEAdapter::Properties NotifyAndRead() {
	BLEAdapter::Properties properties;
	properties.read = true;
	properties.notify = true;
	return properties;
}


// One service with one characteristic: read and notify, one byte of value 0x5A. Pipes: notify is pipe 1, read is pipe 2.
void BuildSample(Collected &collected, std::vector<AciSetup::Binding> &bindings, bool bonding, const BLEAdapter::Uuid &advertisingUuid = BLEAdapter::Uuid()) {
	static uint8 valueStorage[1] = { 0x5A };
	static BLEAdapter::Characteristic characteristic(BLEAdapter::Uuid(0x2A19), NotifyAndRead(), valueStorage, 1);
	static BLEAdapter::Service service(BLEAdapter::Uuid(0x180F));
	service.AddCharacteristic(characteristic);
	characteristic.SetValue(valueStorage, 1);

	AciSetup::Options options;
	options.name = "VHAL";
	options.nameLength = 4;
	options.bonding = bonding;
	options.advertisingServiceUuid = advertisingUuid;

	bindings.assign(1, AciSetup::Binding{});
	uint8 count = 0;
	Collected sink;
	ResultStatus status = AciSetup::Build(&service, options, bindings.data(), 1, count, [&collected](const AciFrame &frame) -> ResultStatus {
		return collected.Add(frame);
	});
	SETUP_EQ(status, ResultStatus::ok);
	SETUP_EQ(count, 1);
}


void TestCrcCheckValue() {
	const char *text = "123456789";
	uint16 crc = AciSetup::Crc16(0xFFFF, reinterpret_cast<const uint8 *>(text), 9);
	SETUP_EQ(crc, 0x29B1);

	uint16 reference = ReferenceCrc16(0xFFFF, reinterpret_cast<const uint8 *>(text), 9);
	SETUP_EQ(reference, 0x29B1);
}


void TestBaseNameRecord() {
	Collected collected;
	std::vector<AciSetup::Binding> bindings;
	BuildSample(collected, bindings, false);

	// Base message 6 carries the name: the scan record type 09h (complete name), the length, then the name (nRF8001.h:34 to :73).
	std::vector<uint8> expected = { 0x19, 0x06, 0x70, 0x16, 0x09, 0x04, 'V', 'H', 'A', 'L',
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 };
	SETUP_BYTES(collected.frames[6], expected);
}


void TestGattBlocksMatchOldDriver() {
	Collected collected;
	std::vector<AciSetup::Binding> bindings;
	BuildSample(collected, bindings, false);

	// Fifteen messages: seven base, the service, the characteristic declaration, its value declaration, one value chunk, the
	// notification configuration (notify adds it), the terminator, the local pipe, and the CRC.
	SETUP_EQ(collected.frames.size(), 15);

	// The service declaration (nRF8001.h:322 to :349): handle 1, type 2800h, value 180Fh little-endian at the end.
	SETUP_BYTES(collected.frames[7], (std::vector<uint8>{ 0x0E, 0x06, 0x20, 0x00, 0x04, 0x04, 0x02, 0x02, 0x00, 0x01, 0x28, 0x00,
		0x01, 0x0F, 0x18 }));

	// The characteristic declaration (nRF8001.h:400 to :420): handle 2, type 2803h, the properties, the value handle 3 low byte
	// first, then the UUID 2A19h little-endian.
	SETUP_BYTES(collected.frames[8], (std::vector<uint8>{ 0x11, 0x06, 0x20, 0x0B, 0x04, 0x04, 0x05, 0x05, 0x00, 0x02, 0x28, 0x03,
		0x01, 0x12, 0x03, 0x00, 0x19, 0x2A }));

	// The value declaration: read and notify access, the capacity 1, the length 1, the value handle 3, the UUID big-endian.
	SETUP_BYTES(collected.frames[9], (std::vector<uint8>{ 0x0C, 0x06, 0x20, 0x19, 0x14, 0x04, 0x01, 0x01, 0x00, 0x03, 0x2A, 0x19,
		0x01 }));

	// The value: one chunk of one byte.
	SETUP_BYTES(collected.frames[10], (std::vector<uint8>{ 0x04, 0x06, 0x20, 0x22, 0x5A }));

	// The client configuration (nRF8001.h:505 to :528): handle 4, type 2902h, ACI_STORE_LOCAL (aci.h:102).
	SETUP_BYTES(collected.frames[11], (std::vector<uint8>{ 0x0E, 0x06, 0x20, 0x23, 0x46, 0x14, 0x03, 0x02, 0x00, 0x04, 0x29, 0x02,
		0x01, 0x00, 0x00 }));

	// The terminator (nRF8001.h:573 to :578).
	SETUP_BYTES(collected.frames[12], (std::vector<uint8>{ 0x04, 0x06, 0x20, 0x2E, 0x00 }));

	// The local pipe (nRF8001.h:665 to :714): flags notify (02h) and read (80h), the value handle 3 and the configuration handle 4,
	// both most significant byte first.
	SETUP_BYTES(collected.frames[13], (std::vector<uint8>{ 0x0D, 0x06, 0x40, 0x00, 0x00, 0x00, 0x01, 0x00, 0x82, 0x04, 0x00, 0x03,
		0x00, 0x04 }));

	// The CRC (nRF8001.h:795 to :798): length 6, type Fh, offset 0, data byte 3, then the CRC over everything before it.
	const std::vector<uint8> &crcFrame = collected.frames[14];
	SETUP_BYTES((std::vector<uint8>(crcFrame.begin(), crcFrame.begin() + 5)), (std::vector<uint8>{ 0x06, 0x06, 0xF0, 0x00, 0x03 }));

	std::vector<uint8> covered;
	for (std::size_t index = 0; index < 14; index++) {
		covered.insert(covered.end(), collected.frames[index].begin(), collected.frames[index].end());
	}
	covered.insert(covered.end(), crcFrame.begin(), crcFrame.begin() + 5);
	uint16 crc = ReferenceCrc16(0xFFFF, covered.data(), covered.size());
	SETUP_EQ(crcFrame[5], crc >> 8);
	SETUP_EQ(crcFrame[6], crc & 0xFF);
	SETUP_EQ(bindings.size(), 1);
	if (!bindings.empty()) {
		SETUP_EQ(bindings[0].valueHandle, 3);
		SETUP_EQ(bindings[0].notifyPipe, 1);
		SETUP_EQ(bindings[0].readPipe, 2);
		SETUP_EQ(bindings[0].writePipe, 0);
	}
}


void TestBondingSetsTheBits() {
	Collected collected;
	std::vector<AciSetup::Binding> bindings;
	BuildSample(collected, bindings, true);

	// Bonding sets the bit of the base message 1 and of the base message 4 that the old driver sets for a bonded table (the flags
	// are written as the old code writes them, not checked against the datasheet).
	SETUP_EQ((collected.frames[1][8] & 0x02), 0x02);
	SETUP_EQ((collected.frames[4][4] & 0x01), 0x01);
}


void TestWithoutAdvertisingElementTheBaseRowsStay() {
	Collected collected;
	std::vector<AciSetup::Binding> bindings;
	BuildSample(collected, bindings, false);

	// No element: base messages 2, 3 and 5 are the table as the old driver writes it (nRF8001.h:34 to :73).
	SETUP_BYTES(collected.frames[2], (std::vector<uint8>{
		0x1F, 0x06, 0x10, 0x1C, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x10, 0x00, 0x03, 0x90, 0x00, 0xFF }));
	SETUP_BYTES(collected.frames[3], (std::vector<uint8>{
		0x1F, 0x06, 0x10, 0x38, 0xFF, 0xFF, 0x02, 0x58,
		0x0A, 0x05, 0x00, 0x00, 0x40, 0x00, 0x00, 0x00,
		0x40, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00,
		0x40, 0x00, 0x01, 0x02, 0x01, 0x02, 0x01, 0x02 }));
	SETUP_BYTES(collected.frames[5], (std::vector<uint8>{
		0x19, 0x06, 0x70, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00 }));
}


// The old begin() with one service UUID (nRF8001.h:280 to :305 at d693b65), written out by hand. Message 2: 40h in data[18] and
// data[22] (bytes 22 and 26), and data[26] = 0 (byte 30; the count of remote custom UUIDs, which is zero here). Message 3: 40h in
// data[16] (byte 20). Message 5: type 06h, length 16 (10h), then the UUID 6E400001-B5A3-F393-E0A9-EB0E24DCCA9E least significant
// byte first (BLEUuid.h:6 to :22). The block's length byte stays 25 (19h): the element is inside it.
void TestAdvertisingElementService128() {
	Collected collected;
	std::vector<AciSetup::Binding> bindings;
	BuildSample(collected, bindings, false, BLEAdapter::Uuid::FromString("6E400001-B5A3-F393-E0A9-EB0E24DCCA9E"));

	SETUP_BYTES(collected.frames[2], (std::vector<uint8>{
		0x1F, 0x06, 0x10, 0x1C, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x40, 0x00,
		0x00, 0x00, 0x50, 0x00, 0x03, 0x90, 0x00, 0xFF }));
	SETUP_BYTES(collected.frames[3], (std::vector<uint8>{
		0x1F, 0x06, 0x10, 0x38, 0xFF, 0xFF, 0x02, 0x58,
		0x0A, 0x05, 0x00, 0x00, 0x40, 0x00, 0x00, 0x00,
		0x40, 0x00, 0x00, 0x00, 0x50, 0x00, 0x00, 0x00,
		0x40, 0x00, 0x01, 0x02, 0x01, 0x02, 0x01, 0x02 }));
	SETUP_BYTES(collected.frames[5], (std::vector<uint8>{
		0x19, 0x06, 0x70, 0x00, 0x06, 0x10, 0x9E, 0xCA,
		0xDC, 0x24, 0x0E, 0xEB, 0xA9, 0xE0, 0x93, 0xF3,
		0xA3, 0xB5, 0x01, 0x00, 0x40, 0x6E, 0x00, 0x00,
		0x00, 0x00 }));
}


// The same with the 16-bit UUID 180Fh: type 02h, length 2, then the UUID least significant byte first (0Fh, 18h).
void TestAdvertisingElementService16() {
	Collected collected;
	std::vector<AciSetup::Binding> bindings;
	BuildSample(collected, bindings, false, BLEAdapter::Uuid(0x180F));

	SETUP_BYTES(collected.frames[2], (std::vector<uint8>{
		0x1F, 0x06, 0x10, 0x1C, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x40, 0x00,
		0x00, 0x00, 0x50, 0x00, 0x03, 0x90, 0x00, 0xFF }));
	SETUP_BYTES(collected.frames[3], (std::vector<uint8>{
		0x1F, 0x06, 0x10, 0x38, 0xFF, 0xFF, 0x02, 0x58,
		0x0A, 0x05, 0x00, 0x00, 0x40, 0x00, 0x00, 0x00,
		0x40, 0x00, 0x00, 0x00, 0x50, 0x00, 0x00, 0x00,
		0x40, 0x00, 0x01, 0x02, 0x01, 0x02, 0x01, 0x02 }));
	SETUP_BYTES(collected.frames[5], (std::vector<uint8>{
		0x19, 0x06, 0x70, 0x00, 0x02, 0x02, 0x0F, 0x18,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00 }));
}


void TestValidateRefusals() {
	static uint8 secureStorage[1] = { 0 };
	static uint8 authStorage[1] = { 0 };
	static uint8 longStorage[21] = {};

	AciSetup::Options plain;
	plain.name = "VHAL";
	plain.nameLength = 4;

	{
		BLEAdapter::Properties readOnly;
		readOnly.read = true;
		BLEAdapter::Characteristic secure(BLEAdapter::Uuid(0x2A19), readOnly, secureStorage, 1);
		secure.readSecurity = BLEAdapter::Security::Encrypted;
		BLEAdapter::Service service(BLEAdapter::Uuid(0x180F));
		service.AddCharacteristic(secure);
		SETUP_EQ(AciSetup::Validate(&service, plain, 16), ResultStatus::invalidParameter);

		AciSetup::Options bonded = plain;
		bonded.bonding = true;
		SETUP_EQ(AciSetup::Validate(&service, bonded, 16), ResultStatus::ok);
	}

	{
		BLEAdapter::Properties readOnly;
		readOnly.read = true;
		BLEAdapter::Characteristic authenticated(BLEAdapter::Uuid(0x2A19), readOnly, authStorage, 1);
		authenticated.readSecurity = BLEAdapter::Security::Authenticated;
		BLEAdapter::Service service(BLEAdapter::Uuid(0x180F));
		service.AddCharacteristic(authenticated);
		SETUP_EQ(AciSetup::Validate(&service, plain, 16), ResultStatus::notSupported);
	}

	{
		BLEAdapter::Properties readOnly;
		readOnly.read = true;
		BLEAdapter::Characteristic tooLong(BLEAdapter::Uuid(0x2A19), readOnly, longStorage, 21);
		BLEAdapter::Service service(BLEAdapter::Uuid(0x180F));
		service.AddCharacteristic(tooLong);
		SETUP_EQ(AciSetup::Validate(&service, plain, 16), ResultStatus::outOfRange);
	}

	{
		BLEAdapter::Properties readOnly;
		readOnly.read = true;
		BLEAdapter::Characteristic piped(BLEAdapter::Uuid(0x2A19), readOnly, secureStorage, 1);
		BLEAdapter::Service service(BLEAdapter::Uuid(0x180F));
		service.AddCharacteristic(piped);
		SETUP_EQ(AciSetup::Validate(&service, plain, 0), ResultStatus::outOfRange);
	}

	{
		BLEAdapter::Properties readOnly;
		readOnly.read = true;
		BLEAdapter::Characteristic plainCharacteristic(BLEAdapter::Uuid(0x2A19), readOnly, secureStorage, 1);
		BLEAdapter::Descriptor clientConfiguration(BLEAdapter::Uuid(BLEAdapter::clientCharacteristicConfigurationUuid), BLEAdapter::Descriptor::Permissions{ true, false },
			secureStorage, 1);
		plainCharacteristic.AddDescriptor(clientConfiguration);
		BLEAdapter::Service service(BLEAdapter::Uuid(0x180F));
		service.AddCharacteristic(plainCharacteristic);
		SETUP_EQ(AciSetup::Validate(&service, plain, 16), ResultStatus::invalidParameter);
	}

	{
		BLEAdapter::Properties readOnly;
		readOnly.read = true;
		BLEAdapter::Characteristic plainCharacteristic(BLEAdapter::Uuid(0x2A19), readOnly, secureStorage, 1);
		BLEAdapter::Descriptor writable(BLEAdapter::Uuid(0x2901), BLEAdapter::Descriptor::Permissions{ true, true }, secureStorage, 1);
		plainCharacteristic.AddDescriptor(writable);
		BLEAdapter::Service service(BLEAdapter::Uuid(0x180F));
		service.AddCharacteristic(plainCharacteristic);
		SETUP_EQ(AciSetup::Validate(&service, plain, 16), ResultStatus::notSupported);
	}
}


} // namespace


int main() {
	TestCrcCheckValue();
	TestBaseNameRecord();
	TestGattBlocksMatchOldDriver();
	TestBondingSetsTheBits();
	TestWithoutAdvertisingElementTheBaseRowsStay();
	TestAdvertisingElementService128();
	TestAdvertisingElementService16();
	TestValidateRefusals();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestAciSetup: %d failure(s)\n", failureCount);
		return 1;
	}

	std::printf("TestAciSetup: all checks passed\n");
	return 0;
}
