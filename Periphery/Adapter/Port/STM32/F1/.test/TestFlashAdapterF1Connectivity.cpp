#define STM32F107xC
#include <VHAL.h>
#include <Stm32F1FlashSim.h>
#include <Adapter/Port/STM32/F1/FLASHAdapterF1.h>
#include <cstdio>


// Page geometry of the F1 FLASH adapter on the connectivity line (STM32F107xC): 2 KB pages (RM0008 table 7), with 256 KB of flash here, so 128
// pages. The page size is the connectivity value of the device macro, as the high density's is.


namespace {


int failureCount = 0;


void ExpectEqual(long long actual, long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestFlashAdapterF1Connectivity.cpp:%d: %s is %lld, expected %lld\n", line, expression, actual, expected);
	}
}


#define CL_EQ(actual, expected) ExpectEqual(static_cast<long long>(actual), static_cast<long long>(expected), #actual, __LINE__)


constexpr uint32 Kb = 1024;
constexpr uint32 PageBytes = 2048;


void TestPageGeometry() {
	ResetFlashModel();
	FakeFlashSizeRegister = 256;
	FLASHAdapterF1 adapter;
	FLASHAdapterF1::Parameters parameters;
	parameters.startAddress = FLASH_BASE;
	parameters.endAddress = static_cast<uint32>(FLASH_BASE) + 256 * Kb;
	adapter.SetParameters(parameters);

	CL_EQ(adapter.GetSectorSize(0), PageBytes);
	CL_EQ(adapter.GetSectorStart(127), FLASH_BASE + 127 * PageBytes);
	CL_EQ(adapter.GetSectorNumber(FLASH_BASE + 256 * Kb - 1), 127);
	CL_EQ(adapter.GetSectorNumber(FLASH_BASE + 256 * Kb), FLASHAdapterF1::NoSector);
}


} // namespace


int main() {
	TestPageGeometry();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestFlashAdapterF1Connectivity: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestFlashAdapterF1Connectivity: all checks passed\n");
	return 0;
}
