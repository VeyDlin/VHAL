#include "Aci/AciSetup.h"
#include "FakeNrf8001.h"
#include <cstdio>
#include <memory>
#include <string>
#include <vector>


// Citations of the old nRF8001 driver (`nRF8001.h`, `BLE*.h`, `utility/...`) refer to it as it was at commit d693b65, before it was removed.
//
// Host tests of the setup builder: the CRC against the check value of CRC-16/CCITT-FALSE, the whole message stream of one service
// with one notifying characteristic, from the stack's attributes at handle 1 to the CRC, against the bytes the old driver writes
// (nRF8001.h:322 to :798, base messages :34 to :73, the stack's attributes BLEPeripheral.h:55 to :59 and :457 to :462), and the
// refusals of Validate. The expected bytes are written out here, each message with its handle, its offset and its pipe; the offsets
// follow the old rule: each block advances the offset by its data length.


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


// One service with one characteristic: read and notify, one byte of value 0x5A. The device name is VHAL and the appearance 0340h.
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
	options.appearance = 0x0340;
	options.advertisingServiceUuid = advertisingUuid;

	bindings.assign(1, AciSetup::Binding{});
	uint8 count = 0;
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


// The whole stream of the sample, from the first attribute of the stack to the CRC. Handles: the Generic Access service 1, the device
// name 2 (value 3), the appearance 4 (value 5), the Generic Attribute service 6, Service Changed 7 (value 8, configuration 9), the
// table's service 10, its characteristic 11 (value 12, configuration 13). Pipes: device name read 1, appearance read 2, Service
// Changed indicate 3, notify 4, read 5. Offsets run on through the attributes, from 0 to 173, and the pipes start at 0 again.
void TestWholeStreamFromHandleOneMatchesOldDriver() {
	Collected collected;
	std::vector<AciSetup::Binding> bindings;
	BuildSample(collected, bindings, false);

	// Thirty messages: seven base, twelve for the stack's attributes, five for the table's service and characteristic, the
	// terminator, four local pipes (three of the stack, one of the table), and the CRC.
	SETUP_EQ(collected.frames.size(), 30);

	// Base message 1 counts four piped characteristics (the stack's three and the table's one) and five pipes (nRF8001.h:262 to :313).
	if (collected.frames.size() > 1) {
		SETUP_EQ(collected.frames[1][10], 4);
		SETUP_EQ(collected.frames[1][12], 5);
	}

	const std::vector<std::vector<uint8>> expectedGatt = {
		// 7: the Generic Access service 1800h at handle 1, offset 0 (nRF8001.h:322 to :349).
		{ 0x0E, 0x06, 0x20, 0x00, 0x04, 0x04, 0x02, 0x02, 0x00, 0x01, 0x28, 0x00, 0x01, 0x00, 0x18 },

		// 8: the device name declaration, handle 2, read, value handle 3, UUID 2A00h, offset 11 (nRF8001.h:400 to :420).
		{ 0x11, 0x06, 0x20, 0x0B, 0x04, 0x04, 0x05, 0x05, 0x00, 0x02, 0x28, 0x03, 0x01, 0x02, 0x03, 0x00, 0x00, 0x2A },

		// 9: its value declaration, read access, capacity 19, length 4 (VHAL), value handle 3, offset 25 (nRF8001.h:459 to :482).
		{ 0x0C, 0x06, 0x20, 0x19, 0x04, 0x04, 0x13, 0x04, 0x00, 0x03, 0x2A, 0x00, 0x01 },

		// 10: the value, one chunk of 19 bytes: VHAL, then zeros to the capacity, offset 34 (nRF8001.h:484 to :503).
		{ 0x16, 0x06, 0x20, 0x22, 0x56, 0x48, 0x41, 0x4C, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
			0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 },

		// 11: the appearance declaration, handle 4, read, value handle 5, UUID 2A01h, offset 53.
		{ 0x11, 0x06, 0x20, 0x35, 0x04, 0x04, 0x05, 0x05, 0x00, 0x04, 0x28, 0x03, 0x01, 0x02, 0x05, 0x00, 0x01, 0x2A },

		// 12: its value declaration, capacity 2, length 2, value handle 5, UUID 2A01h, offset 67.
		{ 0x0C, 0x06, 0x20, 0x43, 0x04, 0x04, 0x02, 0x02, 0x00, 0x05, 0x2A, 0x01, 0x01 },

		// 13: the value, 0340h little-endian, offset 76.
		{ 0x05, 0x06, 0x20, 0x4C, 0x40, 0x03 },

		// 14: the Generic Attribute service 1801h at handle 6, offset 78.
		{ 0x0E, 0x06, 0x20, 0x4E, 0x04, 0x04, 0x02, 0x02, 0x00, 0x06, 0x28, 0x00, 0x01, 0x01, 0x18 },

		// 15: the Service Changed declaration, handle 7, indicate (20h), value handle 8, UUID 2A05h, offset 89.
		{ 0x11, 0x06, 0x20, 0x59, 0x04, 0x04, 0x05, 0x05, 0x00, 0x07, 0x28, 0x03, 0x01, 0x20, 0x08, 0x00, 0x05, 0x2A },

		// 16: its value declaration, indicate access (24h), capacity 4, length 0, value handle 8, offset 103.
		{ 0x0C, 0x06, 0x20, 0x67, 0x24, 0x00, 0x04, 0x00, 0x00, 0x08, 0x2A, 0x05, 0x01 },

		// 17: the value: four zeros, the length is 0, offset 112.
		{ 0x07, 0x06, 0x20, 0x70, 0x00, 0x00, 0x00, 0x00 },

		// 18: the client configuration of Service Changed, handle 9, ACI_STORE_LOCAL, offset 116 (nRF8001.h:505 to :528).
		{ 0x0E, 0x06, 0x20, 0x74, 0x46, 0x14, 0x03, 0x02, 0x00, 0x09, 0x29, 0x02, 0x01, 0x00, 0x00 },

		// 19: the table's service 180Fh at handle 10, offset 127.
		{ 0x0E, 0x06, 0x20, 0x7F, 0x04, 0x04, 0x02, 0x02, 0x00, 0x0A, 0x28, 0x00, 0x01, 0x0F, 0x18 },

		// 20: the table's characteristic declaration, handle 11, read and notify (12h), value handle 12, UUID 2A19h, offset 138.
		{ 0x11, 0x06, 0x20, 0x8A, 0x04, 0x04, 0x05, 0x05, 0x00, 0x0B, 0x28, 0x03, 0x01, 0x12, 0x0C, 0x00, 0x19, 0x2A },

		// 21: its value declaration, notify (10h) and read (04h) access, capacity 1, length 1, value handle 12, offset 152.
		{ 0x0C, 0x06, 0x20, 0x98, 0x14, 0x04, 0x01, 0x01, 0x00, 0x0C, 0x2A, 0x19, 0x01 },

		// 22: the value, one byte 5Ah, offset 161.
		{ 0x04, 0x06, 0x20, 0xA1, 0x5A },

		// 23: the client configuration of the table's characteristic, handle 13, offset 162.
		{ 0x0E, 0x06, 0x20, 0xA2, 0x46, 0x14, 0x03, 0x02, 0x00, 0x0D, 0x29, 0x02, 0x01, 0x00, 0x00 },

		// 24: the terminator of the attribute block, offset 173 (nRF8001.h:573 to :578).
		{ 0x04, 0x06, 0x20, 0xAD, 0x00 },

		// 25: the local pipe of the device name: read (80h), value handle 3, no configuration, pipe 1 (nRF8001.h:665 to :715).
		{ 0x0D, 0x06, 0x40, 0x00, 0x00, 0x00, 0x01, 0x00, 0x80, 0x04, 0x00, 0x03, 0x00, 0x00 },

		// 26: the local pipe of the appearance: read (80h), value handle 5, pipe 2, pipe offset 10.
		{ 0x0D, 0x06, 0x40, 0x0A, 0x00, 0x00, 0x01, 0x00, 0x80, 0x04, 0x00, 0x05, 0x00, 0x00 },

		// 27: the local pipe of Service Changed: indicate (04h), value handle 8, configuration 9, pipe 3, pipe offset 20.
		{ 0x0D, 0x06, 0x40, 0x14, 0x00, 0x00, 0x01, 0x00, 0x04, 0x04, 0x00, 0x08, 0x00, 0x09 },

		// 28: the local pipe of the table's characteristic: notify (02h) and read (80h), value handle 12, configuration 13, pipe 4,
		// pipe offset 30.
		{ 0x0D, 0x06, 0x40, 0x1E, 0x00, 0x00, 0x01, 0x00, 0x82, 0x04, 0x00, 0x0C, 0x00, 0x0D },
	};

	for (std::size_t index = 0; index < expectedGatt.size(); index++) {
		if (7 + index < collected.frames.size()) {
			SETUP_BYTES(collected.frames[7 + index], expectedGatt[index]);
		}
	}

	// The CRC (nRF8001.h:795 to :798): length 6, type Fh, offset 0, data byte 3, then the CRC over every message before it.
	if (collected.frames.size() == 30) {
		const std::vector<uint8> &crcFrame = collected.frames[29];
		SETUP_BYTES((std::vector<uint8>(crcFrame.begin(), crcFrame.begin() + 5)), (std::vector<uint8>{ 0x06, 0x06, 0xF0, 0x00, 0x03 }));

		std::vector<uint8> covered;
		for (std::size_t index = 0; index < 29; index++) {
			covered.insert(covered.end(), collected.frames[index].begin(), collected.frames[index].end());
		}
		covered.insert(covered.end(), crcFrame.begin(), crcFrame.begin() + 5);
		uint16 crc = ReferenceCrc16(0xFFFF, covered.data(), covered.size());
		SETUP_EQ(crcFrame[5], crc >> 8);
		SETUP_EQ(crcFrame[6], crc & 0xFF);
	}

	SETUP_EQ(bindings.size(), 1);
	if (!bindings.empty()) {
		SETUP_EQ(bindings[0].valueHandle, 12);
		SETUP_EQ(bindings[0].configHandle, 13);
		SETUP_EQ(bindings[0].notifyPipe, 4);
		SETUP_EQ(bindings[0].readPipe, 5);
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


// A characteristic count of five-pipe characteristics, each with the same one-byte storage, and the stack's pipes on top.
ResultStatus ValidateFivePipeCharacteristics(uint8 count) {
	static uint8 storage[1] = { 0 };
	BLEAdapter::Properties all;
	all.read = true;
	all.write = true;
	all.writeWithoutResponse = true;
	all.notify = true;
	all.indicate = true;

	BLEAdapter::Service service(BLEAdapter::Uuid(0x180F));
	std::vector<std::unique_ptr<BLEAdapter::Characteristic>> characteristics;
	for (uint8 index = 0; index < count; index++) {
		characteristics.push_back(std::make_unique<BLEAdapter::Characteristic>(BLEAdapter::Uuid(0x2A19), all, storage, 1));
		service.AddCharacteristic(*characteristics.back());
	}

	AciSetup::Options options;
	options.name = "VHAL";
	options.nameLength = 4;
	return AciSetup::Validate(&service, options, 16);
}


void TestPipesCountAgainstTheChipLimit() {
	// Eleven characteristics of five pipes take 55 pipes, and the stack's three make 58, within the 62 of the chip (aci.h:63).
	SETUP_EQ(ValidateFivePipeCharacteristics(11), ResultStatus::ok);

	// Twelve take 60, and with the stack's three, 63: past the limit, so the table is refused.
	SETUP_EQ(ValidateFivePipeCharacteristics(12), ResultStatus::outOfRange);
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
	TestWholeStreamFromHandleOneMatchesOldDriver();
	TestBondingSetsTheBits();
	TestWithoutAdvertisingElementTheBaseRowsStay();
	TestAdvertisingElementService128();
	TestAdvertisingElementService16();
	TestPipesCountAgainstTheChipLimit();
	TestValidateRefusals();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestAciSetup: %d failure(s)\n", failureCount);
		return 1;
	}

	std::printf("TestAciSetup: all checks passed\n");
	return 0;
}
