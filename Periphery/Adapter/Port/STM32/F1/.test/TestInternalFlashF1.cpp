#define STM32F103xB
#include <VHAL.h>
#include <Stm32F1FlashSim.h>
#include <Adapter/Port/STM32/F1/FLASHAdapterF1.h>
#include <Drivers/Memory/RawFlash/InternalFlash.h>
#include <Drivers/Memory/RawFlash/IRawFlash.h>
#include <array>
#include <cstdio>
#include <type_traits>


// The raw flash contract of the F1 FLASH adapter through InternalFlash (Common/Drivers/Memory/RawFlash): the geometry the adapter gives
// (write unit 2 for the half-word, 1 KB erase unit on the medium density, once rule), the region checks of Init, the refusals of Program
// before it touches the flash, and the erase that WaitReady ends inside its bound. A Program that stores is not run here, because its store
// goes to the device address (the host has no memory there). The type check below shows that InternalFlash of this adapter is an IRawFlash,
// which is what FlashEeprom takes in Init.


static_assert(std::is_convertible_v<InternalFlash<FLASHAdapterF1>&, IRawFlash&>, "InternalFlash of the F1 adapter must be an IRawFlash");


namespace {


int failureCount = 0;


void ExpectEqual(long long actual, long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestInternalFlashF1.cpp:%d: %s is %lld, expected %lld\n", line, expression, actual, expected);
	}
}


#define RF_EQ(actual, expected) ExpectEqual(static_cast<long long>(actual), static_cast<long long>(expected), #actual, __LINE__)


constexpr uint32 Kb = 1024;


// A 128 KB part with the region of pages 16 to 31 (16 KB) above the code that ends at FLASH_BASE + 16 KB.
void TestGeometryAndRegion() {
	ResetFlashModel();
	FakeFlashSizeRegister = 128;
	FLASHAdapterF1 adapter;
	InternalFlash<FLASHAdapterF1> flash;
	InternalFlash<FLASHAdapterF1>::FlashRegion region;
	region.start = FLASH_BASE + 16 * Kb;
	region.size = 16 * Kb;

	RF_EQ(flash.Init(adapter, region, FLASH_BASE + 16 * Kb, FLASH_KEY1, FLASH_KEY2), ResultStatus::ok);

	RawFlashGeometry geometry = flash.GetGeometry();
	RF_EQ(geometry.capacity, 16 * Kb);
	RF_EQ(geometry.programSize, 1024);
	RF_EQ(geometry.eraseSize, 1024);
	RF_EQ(geometry.writeUnit, 2);
	RF_EQ(geometry.rewrite == RewriteRule::once, true);
}


// A region below the code, a region that is not whole pages, and a size that the flash does not hold are refused before the adapter is set.
void TestRegionRefusals() {
	ResetFlashModel();
	FakeFlashSizeRegister = 128;
	FLASHAdapterF1 adapter;

	InternalFlash<FLASHAdapterF1> low;
	InternalFlash<FLASHAdapterF1>::FlashRegion below;
	below.start = FLASH_BASE + 8 * Kb;
	below.size = 8 * Kb;
	RF_EQ(low.Init(adapter, below, FLASH_BASE + 16 * Kb, FLASH_KEY1, FLASH_KEY2), ResultStatus::invalidParameter);

	InternalFlash<FLASHAdapterF1> partial;
	InternalFlash<FLASHAdapterF1>::FlashRegion uneven;
	uneven.start = FLASH_BASE + 16 * Kb;
	uneven.size = 1500;
	RF_EQ(partial.Init(adapter, uneven, FLASH_BASE + 16 * Kb, FLASH_KEY1, FLASH_KEY2), ResultStatus::invalidParameter);
	RF_EQ(partial.GetGeometry().capacity, 0);
}


// Program refuses a size that is not whole half-words, and an address that is not on one, before the flash is touched.
void TestProgramRefusals() {
	ResetFlashModel();
	FakeFlashSizeRegister = 128;
	FLASHAdapterF1 adapter;
	InternalFlash<FLASHAdapterF1> flash;
	InternalFlash<FLASHAdapterF1>::FlashRegion region;
	region.start = FLASH_BASE + 16 * Kb;
	region.size = 16 * Kb;
	flash.Init(adapter, region, FLASH_BASE + 16 * Kb, FLASH_KEY1, FLASH_KEY2);

	std::array<uint8, 3> odd{ 1, 2, 3 };
	RawFlashAddress start;
	RF_EQ(flash.Program(start, std::span<const uint8>(odd)), ResultStatus::invalidParameter);

	std::array<uint8, 4> pair{ 1, 2, 3, 4 };
	RawFlashAddress unaligned;
	unaligned.unit = 1;
	RF_EQ(flash.Program(unaligned, std::span<const uint8>(pair)), ResultStatus::invalidParameter);
}


// Erase starts at a page boundary of the region and WaitReady ends it inside the page bound (40 ms, DS5319 Table 28). An address that is
// not on a page is refused.
void TestEraseAndWait() {
	ResetFlashModel();
	FakeFlashSizeRegister = 128;
	FLASHAdapterF1 adapter;
	InternalFlash<FLASHAdapterF1> flash;
	InternalFlash<FLASHAdapterF1>::FlashRegion region;
	region.start = FLASH_BASE + 16 * Kb;
	region.size = 16 * Kb;
	flash.Init(adapter, region, FLASH_BASE + 16 * Kb, FLASH_KEY1, FLASH_KEY2);

	RawFlashAddress misplaced;
	misplaced.unit = 3;
	RF_EQ(flash.Erase(misplaced), ResultStatus::invalidParameter);

	RawFlashAddress page;
	page.unit = 2 * Kb;
	RF_EQ(flash.Erase(page), ResultStatus::ok);
	RF_EQ(flash.IsBusy(), true);
	RF_EQ(flash.WaitReady(40), ResultStatus::ok);
	RF_EQ(flash.IsBusy(), false);
	RF_EQ(FakeFlashRegisters.AR, FLASH_BASE + 18 * 1024);
	RF_EQ(FakeFlashOperation.completedPageErases, 1);
}


} // namespace


int main() {
	TestGeometryAndRegion();
	TestRegionRefusals();
	TestProgramRefusals();
	TestEraseAndWait();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestInternalFlashF1: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestInternalFlashF1: all checks passed\n");
	return 0;
}
