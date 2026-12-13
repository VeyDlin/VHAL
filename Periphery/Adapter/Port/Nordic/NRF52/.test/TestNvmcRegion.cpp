#include <Adapter/Port/Nordic/NRF52/Helper/NvmcRegion.h>
#include <cstdio>


// Host tests of the NVMC region rules: an access inside the region is allowed, and one below it, across its start or end, or after it is
// refused. The sector map and the region bounds are checked too. The region is the one the BSP gives in the demo: 0x26000 to 0xED000,
// with the bootloader at 0xF4000 to 0x100000 outside it. Each check names the defect it covers.


namespace {


int failureCount = 0;


void ExpectEqual(long long actual, long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestNvmcRegion.cpp:%d: %s is %lld, expected %lld\n", line, expression, actual, expected);
	}
}


void ExpectTrue(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestNvmcRegion.cpp:%d: %s is false\n", line, expression);
	}
}


#define NR_EQ(actual, expected) ExpectEqual(static_cast<long long>(actual), static_cast<long long>(expected), #actual, __LINE__)
#define NR_TRUE(condition) ExpectTrue((condition), #condition, __LINE__)


constexpr uint32 pageBytes = 4096U;
constexpr uint64 flashBytes = 1048576ULL;
constexpr uint32 regionStart = 0x26000U;
constexpr uint32 regionEnd = 0xED000U;


// An access inside the region is allowed, including one that ends on the last byte of it.
void CheckInside() {
	NR_TRUE(NvmcRegion::IsInRegion(regionStart, regionEnd, regionStart, pageBytes));
	NR_TRUE(NvmcRegion::IsInRegion(regionStart, regionEnd, regionEnd - 1U, 1U));
	NR_TRUE(NvmcRegion::IsInRegion(regionStart, regionEnd, 0xEC000U, pageBytes));
}


// An access below the region, one that starts below it and crosses into it, one that crosses its end, and one after it are refused.
// The bootloader at 0xF4000 is after the region, so a page there is refused by the same rule.
void CheckOutside() {
	NR_TRUE(!NvmcRegion::IsInRegion(regionStart, regionEnd, 0x25FFFU, 1U));
	NR_TRUE(!NvmcRegion::IsInRegion(regionStart, regionEnd, 0x25FFEU, 4U));
	NR_TRUE(!NvmcRegion::IsInRegion(regionStart, regionEnd, 0x0U, pageBytes));
	NR_TRUE(!NvmcRegion::IsInRegion(regionStart, regionEnd, 0xECFFFU, 2U));
	NR_TRUE(!NvmcRegion::IsInRegion(regionStart, regionEnd, regionEnd, 1U));
	NR_TRUE(!NvmcRegion::IsInRegion(regionStart, regionEnd, 0xF4000U, pageBytes));
	NR_TRUE(!NvmcRegion::IsInRegion(regionStart, regionEnd, 0x10001000U, 4U));
}


// A zero length is refused, and an address near the top of the space is not wrapped to a low one.
void CheckDegenerate() {
	NR_TRUE(!NvmcRegion::IsInRegion(regionStart, regionEnd, regionStart, 0U));
	NR_TRUE(!NvmcRegion::IsInRegion(regionStart, regionEnd, 0xFFFFFFFFU, 2U));
	NR_TRUE(!NvmcRegion::IsInRegion(regionEnd, regionStart, regionStart, 1U));
}


// The region is non-empty, both ends are on a page boundary, and it ends inside the code flash.
void CheckRegionBounds() {
	NR_TRUE(NvmcRegion::IsValidRegion(regionStart, regionEnd, pageBytes, flashBytes));
	NR_TRUE(NvmcRegion::IsValidRegion(0U, 0x100000U, pageBytes, flashBytes));
	NR_TRUE(!NvmcRegion::IsValidRegion(0x26001U, regionEnd, pageBytes, flashBytes));
	NR_TRUE(!NvmcRegion::IsValidRegion(regionStart, 0xED001U, pageBytes, flashBytes));
	NR_TRUE(!NvmcRegion::IsValidRegion(regionStart, 0x101000U, pageBytes, flashBytes));
	NR_TRUE(!NvmcRegion::IsValidRegion(regionEnd, regionStart, pageBytes, flashBytes));
	NR_TRUE(!NvmcRegion::IsValidRegion(regionStart, regionStart, pageBytes, flashBytes));
}


// The page of an address is its offset over the page size; an address at or above the flash size has no page.
void CheckSectorMap() {
	NR_EQ(NvmcRegion::PageOf(regionStart, pageBytes, flashBytes), 0x26U);
	NR_EQ(NvmcRegion::PageOf(0xFFFFFU, pageBytes, flashBytes), 0xFFU);
	NR_EQ(NvmcRegion::PageOf(0x100000U, pageBytes, flashBytes), NvmcRegion::noPage);
	NR_EQ(NvmcRegion::PageOf(0U, 0U, flashBytes), NvmcRegion::noPage);
}


}


int main() {
	CheckInside();
	CheckOutside();
	CheckDegenerate();
	CheckRegionBounds();
	CheckSectorMap();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestNvmcRegion: %d failure(s)\n", failureCount);
		return 1;
	}

	std::printf("TestNvmcRegion: all checks passed\n");
	return 0;
}
