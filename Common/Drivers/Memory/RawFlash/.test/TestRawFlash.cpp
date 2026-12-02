#include <Drivers/Memory/RawFlash/IRawFlash.h>
#include <cstdio>


// Host tests of the raw flash contract: the geometry defaults and the shared address and range check. The check is protected,
// so a test reaches it through a derived class that only forwards to it. Each check names the defect it covers.


namespace {


int failureCount = 0;


void ExpectEqual(long long actual, long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestRawFlash.cpp:%d: %s is %lld, expected %lld\n", line, expression, actual, expected);
	}
}


#define RF_EQ(actual, expected) ExpectEqual(static_cast<long long>(actual), static_cast<long long>(expected), #actual, __LINE__)


// Forwards to the protected check of the contract, so the tests can call it.
struct RangeChecker : public IRawFlash {
	static ResultStatus Check(const RawFlashGeometry& geometry, RawFlashAddress address, uint64 size) {
		return CheckRange(geometry, address, size);
	}
};


RawFlashGeometry NorGeometry(uint64 capacity) {
	RawFlashGeometry geometry;
	geometry.capacity = capacity;
	geometry.addressUnit = 1;
	geometry.programSize = 256;
	geometry.eraseSize = 4096;
	return geometry;
}


RawFlashAddress At(uint32 unit, uint32 offset) {
	RawFlashAddress address;
	address.unit = unit;
	address.offset = offset;
	return address;
}


// Defaults: an uninitialised part reports no capacity, one byte per address unit, and a single die.
void TestGeometryDefaults() {
	RawFlashGeometry geometry;
	RF_EQ(geometry.capacity, 0);
	RF_EQ(geometry.addressUnit, 1);
	RF_EQ(geometry.programSize, 0);
	RF_EQ(geometry.eraseSize, 0);
	RF_EQ(geometry.dieCount, 1);

	RawFlashAddress address;
	RF_EQ(address.unit, 0);
	RF_EQ(address.offset, 0);
}


// A range inside the part is accepted, and one that ends exactly at the capacity is accepted too.
void TestRangeInside() {
	RawFlashGeometry geometry = NorGeometry(16u * 1024u * 1024u);
	RF_EQ(RangeChecker::Check(geometry, At(0, 0), 256), ResultStatus::ok);
	RF_EQ(RangeChecker::Check(geometry, At(0xFFF000u, 0), 4096), ResultStatus::ok);
}


// One byte past the end is outOfRange, so a range that crosses the capacity is never accepted.
void TestRangePastEnd() {
	RawFlashGeometry geometry = NorGeometry(16u * 1024u * 1024u);
	RF_EQ(RangeChecker::Check(geometry, At(0xFFF000u, 0), 4097), ResultStatus::outOfRange);
	RF_EQ(RangeChecker::Check(geometry, At(0xFFFFFFu, 0), 2), ResultStatus::outOfRange);
}


// A start at the capacity is accepted for an empty range and refused for one byte. A start past the capacity is refused.
void TestStartAtAndPastCapacity() {
	RawFlashGeometry geometry = NorGeometry(16u * 1024u * 1024u);
	RF_EQ(RangeChecker::Check(geometry, At(0x1000000u, 0), 0), ResultStatus::ok);
	RF_EQ(RangeChecker::Check(geometry, At(0x1000000u, 0), 1), ResultStatus::outOfRange);
	RF_EQ(RangeChecker::Check(geometry, At(0x1000001u, 0), 0), ResultStatus::outOfRange);
}


// The comparison is in 64 bits. In a part of 2^33 bytes, a range from address 2^32 - 1 has room for 2^32 + 1 bytes: that many
// end exactly at the capacity, and one more is outside. A 32-bit sum would wrap the end and accept it.
void TestSixtyFourBitCompare() {
	uint64 fourGiB = static_cast<uint64>(1) << 32;
	RawFlashGeometry geometry = NorGeometry(static_cast<uint64>(1) << 33);
	RF_EQ(RangeChecker::Check(geometry, At(0xFFFFFFFFu, 0), fourGiB + 1), ResultStatus::ok);
	RF_EQ(RangeChecker::Check(geometry, At(0xFFFFFFFFu, 0), fourGiB + 2), ResultStatus::outOfRange);
}


// On NOR the address unit is one byte, so a nonzero offset is invalidParameter, and so is an offset equal to the unit.
void TestNorOffsetRefused() {
	RawFlashGeometry geometry = NorGeometry(16u * 1024u * 1024u);
	RF_EQ(RangeChecker::Check(geometry, At(0, 1), 1), ResultStatus::invalidParameter);
	RF_EQ(RangeChecker::Check(geometry, At(0, 1), 0), ResultStatus::invalidParameter);
}


// The unit and the offset of a NAND-shaped address: a 4096-byte page and a column inside it. The start is taken in 64 bits, so
// the last page of a 2^44-byte part is reached, and an offset equal to the page size is refused.
void TestNandShapedAddress() {
	RawFlashGeometry geometry;
	geometry.capacity = static_cast<uint64>(1) << 44;
	geometry.addressUnit = 4096;
	RF_EQ(RangeChecker::Check(geometry, At(0xFFFFFFFFu, 4095), 1), ResultStatus::ok);
	RF_EQ(RangeChecker::Check(geometry, At(0xFFFFFFFFu, 4096), 1), ResultStatus::invalidParameter);
}


// An uninitialised geometry (capacity 0) accepts only the empty range at address 0.
void TestZeroCapacity() {
	RawFlashGeometry geometry = NorGeometry(0);
	RF_EQ(RangeChecker::Check(geometry, At(0, 0), 0), ResultStatus::ok);
	RF_EQ(RangeChecker::Check(geometry, At(0, 0), 1), ResultStatus::outOfRange);
}


} // namespace


int main() {
	TestGeometryDefaults();
	TestRangeInside();
	TestRangePastEnd();
	TestStartAtAndPastCapacity();
	TestSixtyFourBitCompare();
	TestNorOffsetRefused();
	TestNandShapedAddress();
	TestZeroCapacity();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestRawFlash: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestRawFlash: all checks passed\n");
	return 0;
}
