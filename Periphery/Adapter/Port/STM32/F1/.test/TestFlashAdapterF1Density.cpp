#define STM32F103xE
#include <VHAL.h>
#include <Stm32F1FlashSim.h>
#include <Adapter/Port/STM32/F1/FLASHAdapterF1.h>
#include <cstdio>


// Page geometry of the F1 FLASH adapter for the high density (STM32F103xE): the page is 2 KB, from the device macro, and the page count
// comes from the flash-size register (RM0008 table 6). A page erase on this density writes its page address into AR.


namespace {


int failureCount = 0;


void ExpectEqual(long long actual, long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestFlashAdapterF1Density.cpp:%d: %s is %lld, expected %lld\n", line, expression, actual, expected);
	}
}


#define DN_EQ(actual, expected) ExpectEqual(static_cast<long long>(actual), static_cast<long long>(expected), #actual, __LINE__)


constexpr uint32 Kb = 1024;
constexpr uint32 PageBytes = 2048;


void TestPageGeometry() {
	ResetFlashModel();
	FakeFlashSizeRegister = 512;
	FLASHAdapterF1 adapter;
	FLASHAdapterF1::Parameters parameters;
	parameters.startAddress = FLASH_BASE;
	parameters.endAddress = static_cast<uint32>(FLASH_BASE) + 512 * Kb;
	adapter.SetParameters(parameters);

	DN_EQ(adapter.GetSectorSize(0), PageBytes);
	DN_EQ(adapter.GetSectorStart(3), FLASH_BASE + 3 * PageBytes);
	DN_EQ(adapter.GetSectorNumber(FLASH_BASE + 512 * Kb - 1), 255);
	DN_EQ(adapter.GetSectorNumber(FLASH_BASE + 512 * Kb), FLASHAdapterF1::NoSector);
	DN_EQ(adapter.GetEraseTimeoutMs(255), 40);
	DN_EQ(adapter.GetEraseTimeoutMs(256), 0);
}


void TestPageEraseWritesPageAddress() {
	ResetFlashModel();
	FakeFlashSizeRegister = 512;
	FLASHAdapterF1 adapter;
	FLASHAdapterF1::Parameters parameters;
	parameters.startAddress = FLASH_BASE;
	parameters.endAddress = static_cast<uint32>(FLASH_BASE) + 512 * Kb;
	adapter.SetParameters(parameters);
	adapter.Unlock();

	DN_EQ(adapter.SectorErase(3), ResultStatus::ok);
	DN_EQ(FakeFlashRegisters.AR, FLASH_BASE + 3 * PageBytes);
	DN_EQ(FakeFlashOperation.completedPageErases, 1);
}


} // namespace


int main() {
	TestPageGeometry();
	TestPageEraseWritesPageAddress();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestFlashAdapterF1Density: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestFlashAdapterF1Density: all checks passed\n");
	return 0;
}
