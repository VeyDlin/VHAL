#include <Drivers/Bus/FlashBus/SpiFlashBus.h>
#include <Drivers/Memory/NOR/SpiNor.h>
#include <Drivers/Memory/NOR/SpiNorChip.h>
#include <Drivers/Memory/NOR/SpiNorSfdp.h>
#include "SfdpFixtures.h"
#include "SimSpiNor.h"
#include <array>
#include <cstdio>
#include <vector>


// Host tests of SpiNorSfdp::Discover. The table is the S25FL128L's (SfdpFixtures.h), read over the chip model through the plain SPI
// bus. A refused table changes one field of it, and the test names that field and says why. Every test asserts that the model
// counted no breach, and that a refused part is left untouched.


namespace {


int failureCount = 0;


void ExpectEqual(long long actual, long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestSpiNorSfdp.cpp:%d: %s is %lld, expected %lld\n", line, expression, actual, expected);
	}
}


#define SFDP_EQ(actual, expected) ExpectEqual(static_cast<long long>(actual), static_cast<long long>(expected), #actual, __LINE__)


// No breach was counted by the model: no ignored command, no unknown command, no access the part would refuse.
void ExpectNoBreach(const SimNorCounters& counters, int line) {
	ExpectEqual(counters.ignoredWhileBusy, 0, "ignoredWhileBusy", line);
	ExpectEqual(counters.ignoredPowerDown, 0, "ignoredPowerDown", line);
	ExpectEqual(counters.unknownCommands, 0, "unknownCommands", line);
	ExpectEqual(counters.incompleteCommand, 0, "incompleteCommand", line);
	ExpectEqual(counters.badDieId, 0, "badDieId", line);
}


#define SFDP_NO_BREACH(chip) ExpectNoBreach((chip).Counters(), __LINE__)


// A refused part is not filled: no capacity, no ID, and no SFDP flag.
void ExpectUntouched(const SpiNorChip& part, int line) {
	ExpectEqual(static_cast<long long>(part.capacity), 0, "part.capacity", line);
	ExpectEqual(part.sfdp, 0, "part.sfdp", line);
	ExpectEqual(part.jedecId == std::array<uint8, 3>{}, 1, "part.jedecId is zero", line);
}


#define SFDP_UNTOUCHED(part) ExpectUntouched((part), __LINE__)


// Discover on the S25FL128L with the given SFDP space, at chip index 0. The model is checked for a breach after the call.
ResultStatus DiscoverSpace(const std::vector<uint8>& space, SpiNorChip& part) {
	SimSpiNor chip(S25Fl128lFixture(space));
	SpiFlashBus<SimSpiNor> bus(chip);
	ResultStatus status = SpiNorSfdp::Discover(bus, 0, part);
	SFDP_NO_BREACH(chip);
	return status;
}


// The table of the part is built from the S25FL128L's SFDP bytes: the ID from 9Fh, the capacity from DWORD 2, the page from DWORD 11, a
// 4 KB sector, one die, the SFDP flag, and no operation maxima (the table has none that the part's bounds need).
void TestDiscoverBuildsPart() {
	SpiNorChip part;
	SFDP_EQ(DiscoverSpace(S25Fl128lSfdpSpace(), part), ResultStatus::ok);
	SFDP_EQ(part.jedecId[0], 0x01);
	SFDP_EQ(part.jedecId[1], 0x60);
	SFDP_EQ(part.jedecId[2], 0x18);
	SFDP_EQ(part.alternateJedecId[0], 0);
	SFDP_EQ(part.alternateJedecId[1], 0);
	SFDP_EQ(part.alternateJedecId[2], 0);
	SFDP_EQ(part.capacity, 16u * 1024u * 1024u);
	SFDP_EQ(part.dieCount, 1);
	SFDP_EQ(part.pageBytes, 256);
	SFDP_EQ(part.sectorBytes, 4096);
	SFDP_EQ(part.programMaxMs, 0);
	SFDP_EQ(part.sectorEraseMaxMs, 0);
	SFDP_EQ(part.block32EraseMaxMs, 0);
	SFDP_EQ(part.block64EraseMaxMs, 0);
	SFDP_EQ(part.chipEraseMaxMs, 0);
	SFDP_EQ(part.sfdp, 1);
}


// A discovered part is named in a driver, which initializes and reports sfdpPresent. The caller sets busyTimeoutMs, because the table
// gives no maxima.
void TestDiscoveredPartInitializes() {
	SimSpiNor chip(S25Fl128lFixture(S25Fl128lSfdpSpace()));
	SpiFlashBus<SimSpiNor> bus(chip);
	SpiNorChip part;
	SFDP_EQ(SpiNorSfdp::Discover(bus, 0, part), ResultStatus::ok);

	SpiNor<Address3>::Config config;
	config.part = &part;
	config.busyTimeoutMs = 10;
	SpiNor<Address3> flash(bus, config);

	SFDP_EQ(flash.Init(), ResultStatus::ok);
	RawFlashGeometry geometry = flash.GetGeometry();
	SFDP_EQ(geometry.capacity, 16u * 1024u * 1024u);
	SFDP_EQ(geometry.programSize, 256);
	SFDP_EQ(geometry.eraseSize, 4096);
	SFDP_EQ(geometry.dieCount, 1);

	RawFlashIdentity identity;
	SFDP_EQ(flash.Identify(identity), ResultStatus::ok);
	SFDP_EQ(identity.manufacturer, 0x01);
	SFDP_EQ(identity.memoryType, 0x60);
	SFDP_EQ(identity.capacityCode, 0x18);
	SFDP_EQ(identity.sfdpPresent, 1);
	SFDP_NO_BREACH(chip);
}


// The signature byte 01h is F (46h, Table 50, page 141). It is changed to A (41h), so the signature reads SADP and the table is not
// SFDP: notRecognized.
void TestWrongSignatureRefused() {
	std::vector<uint8> space = S25Fl128lSfdpSpace();
	space[0x01] = 0x41;

	SpiNorChip part;
	SFDP_EQ(DiscoverSpace(space, part), ResultStatus::notRecognized);
	SFDP_UNTOUCHED(part);
}


// Case (c): an unknown ID with no SFDP, so every byte of the space is FFh. 9Fh answers a part, but the table is not SFDP: notRecognized.
// The ID bytes 12h, 34h and 56h are a test value, no part's 9Fh answer.
void TestUnknownIdWithoutSfdpRefused() {
	SimNorFixture fixture = S25Fl128lFixture(std::vector<uint8>());
	fixture.jedecId = std::array<uint8, 3>{ 0x12, 0x34, 0x56 };

	SimSpiNor chip(fixture);
	SpiFlashBus<SimSpiNor> bus(chip);
	SpiNorChip part;
	SFDP_EQ(SpiNorSfdp::Discover(bus, 0, part), ResultStatus::notRecognized);
	SFDP_UNTOUCHED(part);
	SFDP_NO_BREACH(chip);
}


// A bus with no part answers FFh to 9Fh, and Discover reports notExist before it reads the table.
void TestNoPartRefused() {
	SimNorFixture fixture = S25Fl128lFixture(S25Fl128lSfdpSpace());
	fixture.jedecId = std::array<uint8, 3>{ 0xFF, 0xFF, 0xFF };

	SimSpiNor chip(fixture);
	SpiFlashBus<SimSpiNor> bus(chip);
	SpiNorChip part;
	SFDP_EQ(SpiNorSfdp::Discover(bus, 0, part), ResultStatus::notExist);
	SFDP_UNTOUCHED(part);
	SFDP_EQ(chip.Counters().sfdpReads, 0);
}


// The ID LSB of the first parameter header (byte 08h, Table 50, page 141) is 00h, the JEDEC basic table. It is changed to 01h, which
// names no table the driver reads, and the second header is the 4-byte address table (84h). The table has no BFPT header: notRecognized.
void TestNoBfptHeaderRefused() {
	std::vector<uint8> space = S25Fl128lSfdpSpace();
	space[0x08] = 0x01;

	SpiNorChip part;
	SFDP_EQ(DiscoverSpace(space, part), ResultStatus::notRecognized);
	SFDP_UNTOUCHED(part);
}


// The density is DWORD 2 of the basic table (bytes 04h to 07h, page 142), at 0304h to 0307h. Byte 07h (0307h) is 07h for 128 Mb. It is
// changed to 0Fh, the source's own 256 Mb value (0FFFFFFFh, page 142): 32 MiB, above the 3-byte policy's 16 MiB. notSupported.
void TestAboveSixteenMbRefused() {
	std::vector<uint8> space = S25Fl128lSfdpSpace();
	space[0x307] = 0x0F;

	SpiNorChip part;
	SFDP_EQ(DiscoverSpace(space, part), ResultStatus::notSupported);
	SFDP_UNTOUCHED(part);
}


// The table's byte 07h (0307h) is changed from 07h to 80h, so DWORD 2 bit 31 is set. The source prints the density as zero-based bits in
// DWORD 2 and no encoding that uses bit 31 (page 142), so the driver cannot read the density and refuses the table: notSupported.
void TestDensityBitThirtyOneRefused() {
	std::vector<uint8> space = S25Fl128lSfdpSpace();
	space[0x307] = 0x80;

	SpiNorChip part;
	SFDP_EQ(DiscoverSpace(space, part), ResultStatus::notSupported);
	SFDP_UNTOUCHED(part);
}


// The 4 KB erase instruction is the table's byte 01h (0301h, bits 15:8 of DWORD 1, page 142), 20h. It is changed to 52h, so the
// uniform 4 KB erase has no opcode 20h and the driver's erase would not match the table: notSupported.
void TestNoUniform4KbEraseRefused() {
	std::vector<uint8> space = S25Fl128lSfdpSpace();
	space[0x301] = 0x52;

	SpiNorChip part;
	SFDP_EQ(DiscoverSpace(space, part), ResultStatus::notSupported);
	SFDP_UNTOUCHED(part);
}


// The address bytes are DWORD 1 bits 18:17 (Table 51, page 142), printed as 01b (3 or 4). The table's byte 02h (0302h, bits 23:16) is
// changed from FBh to FDh, which sets bit 18 and clears bit 17, so the field reads 10b. The driver accepts 00b and 01b only: notSupported.
// (The flash design's bits 23:22 are not this field.)
void TestAddressBytesRefused() {
	std::vector<uint8> space = S25Fl128lSfdpSpace();
	space[0x302] = 0xFD;

	SpiNorChip part;
	SFDP_EQ(DiscoverSpace(space, part), ResultStatus::notSupported);
	SFDP_UNTOUCHED(part);
}


// The header's table length (byte 0Bh, page 141) is 10h DWORDs. It is changed to 08h, so the table is shorter than the 9 DWORDs the
// driver needs for the fields it reads (the uniform erase, the address bytes, the density): notSupported.
void TestShortBfptRefused() {
	std::vector<uint8> space = S25Fl128lSfdpSpace();
	space[0x0B] = 0x08;

	SpiNorChip part;
	SFDP_EQ(DiscoverSpace(space, part), ResultStatus::notSupported);
	SFDP_UNTOUCHED(part);
}


// Discover on the W25Q128 with the 9-DWORD space, at chip index 0. The model is checked for a breach after the call.
ResultStatus DiscoverW25Q128Space(const std::vector<uint8>& space, SpiNorChip& part) {
	SimSpiNor chip(W25Q128NineDwordFixture(space));
	SpiFlashBus<SimSpiNor> bus(chip);
	ResultStatus status = SpiNorSfdp::Discover(bus, 0, part);
	SFDP_NO_BREACH(chip);
	return status;
}


// The 9-DWORD table of the W25Q128 has no DWORD 11, so the page is the driver's 256 bytes. Its address field is 00b (3 bytes only), which
// the driver accepts. The capacity is DWORD 2 (07FFFFFFh): 16 MiB. The sector is the uniform 4 KB erase.
void TestNineDwordTableBuildsPart() {
	SpiNorChip part;
	SFDP_EQ(DiscoverW25Q128Space(W25Q128NineDwordSfdpSpace(), part), ResultStatus::ok);
	SFDP_EQ(part.jedecId[0], 0xEF);
	SFDP_EQ(part.jedecId[1], 0x40);
	SFDP_EQ(part.jedecId[2], 0x18);
	SFDP_EQ(part.capacity, 16u * 1024u * 1024u);
	SFDP_EQ(part.dieCount, 1);
	SFDP_EQ(part.pageBytes, 256);
	SFDP_EQ(part.sectorBytes, 4096);
	SFDP_EQ(part.sfdp, 1);
}


// DWORD 1 bits 18:17 are the address bytes. Byte 82h holds bits 23:16 of DWORD 1 (bit 17 is bit 1 of byte 82h, bit 18 is bit 2). It is
// changed from F1h to F5h, so the field reads 10b (4-byte only). The driver refuses it: notSupported.
void TestNineDwordFourByteAddressRefused() {
	std::vector<uint8> space = W25Q128NineDwordSfdpSpace();
	space[0x82] = 0xF5;

	SpiNorChip part;
	SFDP_EQ(DiscoverW25Q128Space(space, part), ResultStatus::notSupported);
	SFDP_UNTOUCHED(part);
}


// The header's table length (byte 0Bh) is 09h DWORDs. It is changed to 08h, so the table is one DWORD short of the minimum: notSupported.
void TestNineDwordEightDwordTableRefused() {
	std::vector<uint8> space = W25Q128NineDwordSfdpSpace();
	space[0x0B] = 0x08;

	SpiNorChip part;
	SFDP_EQ(DiscoverW25Q128Space(space, part), ResultStatus::notSupported);
	SFDP_UNTOUCHED(part);
}


// The chip index must be below the bus's chip count. A plain SPI bus has one chip, so index 1 is refused before any byte is sent.
void TestChipIndexRefused() {
	SimSpiNor chip(S25Fl128lFixture(S25Fl128lSfdpSpace()));
	SpiFlashBus<SimSpiNor> bus(chip);
	SpiNorChip part;
	SFDP_EQ(SpiNorSfdp::Discover(bus, 1, part), ResultStatus::invalidParameter);
	SFDP_UNTOUCHED(part);
	SFDP_EQ(chip.Counters().commands, 0);
}


} // namespace


int main() {
	TestDiscoverBuildsPart();
	TestDiscoveredPartInitializes();
	TestWrongSignatureRefused();
	TestUnknownIdWithoutSfdpRefused();
	TestNoPartRefused();
	TestNoBfptHeaderRefused();
	TestAboveSixteenMbRefused();
	TestDensityBitThirtyOneRefused();
	TestNoUniform4KbEraseRefused();
	TestAddressBytesRefused();
	TestShortBfptRefused();
	TestNineDwordTableBuildsPart();
	TestNineDwordFourByteAddressRefused();
	TestNineDwordEightDwordTableRefused();
	TestChipIndexRefused();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestSpiNorSfdp: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestSpiNorSfdp: all checks passed\n");
	return 0;
}
