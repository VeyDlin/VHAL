#include <Drivers/Interface/RegisterBus/RegisterScriptRun.h>
#include <Utilities/Data/RegisterMap/RegisterScript.h>
#include "FakeRegisterBus.h"
#include "SimCheck.h"
#include <array>
#include <cstdio>
#include <span>


// The vendor table form and a long run of raw rows, both over the register bus fake. The 200-pair table is one WriteList row of
// 602 bytes, plus the 4-byte head: 606 bytes. The 100 plain writes are 100 rows of 3 bytes, plus the head: 304 bytes.
//
// The pairs are illustrative; the chip is not named in the repository.


constexpr std::array<ScriptPair, 200> MakeVendorPairs() {
	std::array<ScriptPair, 200> pairs{};
	for (std::size_t index = 0; index < pairs.size(); index++) {
		pairs[index] = ScriptPair{ static_cast<uint16>(0x3000 + index * 2), static_cast<uint16>(index & 0xFF) };
	}
	return pairs;
}


constexpr auto vendorPairs = MakeVendorPairs();
constexpr RegisterScript<606> Vendor = RawScript<0x3C, 16, 8>()
	.Pairs(vendorPairs)
	.Build();


using WriteRowsBuilder = RawScriptBuilder<0x68, 8, 8, 1024>;


constexpr WriteRowsBuilder MakeWriteRows(std::size_t count) {
	if (count == 0) {
		return WriteRowsBuilder{};
	}
	return MakeWriteRows(count - 1).Write(static_cast<uint16>(0x20 + count - 1), static_cast<uint16>(count));
}


constexpr WriteRowsBuilder rowsBuilder = MakeWriteRows(100);
constexpr RegisterScript<304> WriteRows = rowsBuilder;


static_assert(Vendor.size == 606);
static_assert(Vendor.bytes[4] == 0x91);
static_assert(Vendor.bytes[5] == 200);
static_assert(Vendor.bytes[6] == 0x30 && Vendor.bytes[7] == 0x00 && Vendor.bytes[8] == 0x00);
static_assert(OpsOf(Vendor) == (1u << 9));
static_assert(!UsesImageOf(Vendor));

static_assert(WriteRows.size == 304);
static_assert(OpsOf(WriteRows) == (1u << 0));
static_assert(OpsOf(WriteRows) != 0);


void TestVendorTable() {
	FakeRegisterBus bus;
	RegisterFailure failure = RunScript<OpsOf(Vendor), UsesImageOf(Vendor)>(Vendor.Bytes(), RefOf(bus), RegisterImageView{});
	SimCheck(failure.status == ResultStatus::ok);
	SimCheck(failure.index == 1);
	SimCheck(failure.pair == 0);
	SimCheck(bus.log.size() == 200);
	SimCheck(bus.memory[0x3000] == 0x00);
	SimCheck(bus.memory[0x3000 + 2 * 100] == 100);
	SimCheck(bus.memory[0x3000 + 2 * 199] == 199);
}


void TestVendorPairFailure() {
	FakeRegisterBus bus;
	bus.failAfterWrites = 150;
	RegisterFailure failure = RunScript<OpsOf(Vendor), UsesImageOf(Vendor)>(Vendor.Bytes(), RefOf(bus), RegisterImageView{});
	SimCheck(failure.status == ResultStatus::busy);
	SimCheck(failure.index == 0);
	SimCheck(failure.pair == 150);
	SimCheck(bus.memory[0x3000 + 2 * 149] == 149);
	SimCheck(bus.memory[0x3000 + 2 * 150] == 0);
}


void TestHundredWriteRows() {
	FakeRegisterBus bus;
	RegisterFailure failure = RunScript<OpsOf(WriteRows), UsesImageOf(WriteRows)>(WriteRows.Bytes(), RefOf(bus), RegisterImageView{});
	SimCheck(failure.status == ResultStatus::ok);
	SimCheck(failure.index == 100);
	SimCheck(bus.log.size() == 100);
	SimCheck(bus.memory[0x20] == 1);
	SimCheck(bus.memory[0x20 + 50] == 51);
	SimCheck(bus.memory[0x20 + 99] == 100);

	for (std::size_t index = 0; index < 100; index++) {
		if (bus.memory[0x20 + index] != index + 1) {
			simFailures++;
			std::printf("row %zu holds %u, expected %zu\n", index, static_cast<unsigned>(bus.memory[0x20 + index]), index + 1);
		}
	}
}


int main() {
	TestVendorTable();
	TestVendorPairFailure();
	TestHundredWriteRows();

	if (simFailures != 0) {
		std::printf("TestRegisterScriptVendor: %d check(s) failed\n", simFailures);
		return 1;
	}

	std::printf("TestRegisterScriptVendor: every check holds\n");
	return 0;
}
