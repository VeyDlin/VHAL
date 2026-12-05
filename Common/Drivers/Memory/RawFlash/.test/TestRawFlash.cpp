#include <Drivers/Memory/RawFlash/IRawFlash.h>
#include <array>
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


// The write unit defaults to one byte and the rewrite rule to clearBits, so every existing NOR driver keeps its behaviour. A part
// that programs a double word once is described by writeUnit 8 and the once rule.
void TestWriteUnitAndRewriteDefaults() {
	RawFlashGeometry geometry;
	RF_EQ(geometry.writeUnit, 1);
	RF_EQ(geometry.rewrite, RewriteRule::clearBits);

	geometry.writeUnit = 8;
	geometry.rewrite = RewriteRule::once;
	RF_EQ(geometry.writeUnit, 8);
	RF_EQ(geometry.rewrite, RewriteRule::once);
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


// A part for the shared read: it records each raw read it is asked for, and every other operation is a stub.
struct RecordingPart : public IRawFlash {
	RawFlashGeometry geometry;
	RawFlashAddress lastRead;
	int readCount = 0;

	RawFlashGeometry GetGeometry() const override {
		return geometry;
	}

	ResultStatus Identify(RawFlashIdentity& identity) override {
		(void)identity;
		return ResultStatus::notExist;
	}

	ResultStatus Read(RawFlashAddress address, std::span<uint8> data) override {
		(void)data;
		lastRead = address;
		readCount++;
		return ResultStatus::ok;
	}

	ResultStatus Program(RawFlashAddress address, std::span<const uint8> data) override {
		(void)address;
		(void)data;
		return ResultStatus::notSupported;
	}

	ResultStatus Erase(RawFlashAddress address) override {
		(void)address;
		return ResultStatus::notSupported;
	}

	ResultStatus EraseAll() override {
		return ResultStatus::notSupported;
	}

	bool IsBusy() override {
		return false;
	}

	ResultStatus WaitReady(uint32 timeoutMs) override {
		(void)timeoutMs;
		return ResultStatus::ok;
	}
};


// The shared read forwards a byte address as a RawFlashAddress with offset 0, and GetCapacity returns the geometry's capacity.
void TestSharedReadForwardsWithOffsetZero() {
	RecordingPart part;
	part.geometry = NorGeometry(16u * 1024u * 1024u);
	IRawFlash& flash = part;
	std::array<uint8, 4> data{};

	RF_EQ(flash.GetCapacity(), 16u * 1024u * 1024u);
	RF_EQ(flash.Read(0x1234u, data), ResultStatus::ok);
	RF_EQ(part.readCount, 1);
	RF_EQ(part.lastRead.unit, 0x1234u);
	RF_EQ(part.lastRead.offset, 0);
}


// The shared read checks the range before it forwards: a range past the capacity is outOfRange and is never forwarded, the last
// byte is forwarded, and an empty read at the capacity is forwarded.
void TestSharedReadRange() {
	RecordingPart part;
	part.geometry = NorGeometry(16u * 1024u * 1024u);
	IRawFlash& flash = part;
	std::array<uint8, 2> two{};
	std::array<uint8, 1> one{};
	std::array<uint8, 0> none{};

	RF_EQ(flash.Read(16u * 1024u * 1024u - 1, two), ResultStatus::outOfRange);
	RF_EQ(part.readCount, 0);
	RF_EQ(flash.Read(16u * 1024u * 1024u - 1, one), ResultStatus::ok);
	RF_EQ(part.readCount, 1);
	RF_EQ(flash.Read(16u * 1024u * 1024u, none), ResultStatus::ok);
	RF_EQ(part.readCount, 2);
	RF_EQ(flash.Read(16u * 1024u * 1024u + 1, none), ResultStatus::outOfRange);
	RF_EQ(part.readCount, 2);
}


// Before initialisation the capacity is 0, and every shared read is noInit without a forwarded read.
void TestSharedReadNoInit() {
	RecordingPart part;
	part.geometry = NorGeometry(0);
	IRawFlash& flash = part;
	std::array<uint8, 4> data{};

	RF_EQ(flash.GetCapacity(), 0);
	RF_EQ(flash.Read(0, data), ResultStatus::noInit);
	RF_EQ(flash.Read(0, std::span<uint8>()), ResultStatus::noInit);
	RF_EQ(part.readCount, 0);
}


// The capacity is 32-bit. A part whose geometry is above 4 GiB reports the largest 32-bit capacity, so the shared range check
// never accepts a byte past what the 32-bit address can name.
void TestCapacityClampsAboveFourGiB() {
	RecordingPart part;
	part.geometry = NorGeometry(static_cast<uint64>(1) << 33);
	IRawFlash& flash = part;

	RF_EQ(flash.GetCapacity(), 0xFFFFFFFFu);
}


} // namespace


int main() {
	TestGeometryDefaults();
	TestWriteUnitAndRewriteDefaults();
	TestRangeInside();
	TestRangePastEnd();
	TestStartAtAndPastCapacity();
	TestSixtyFourBitCompare();
	TestNorOffsetRefused();
	TestNandShapedAddress();
	TestZeroCapacity();
	TestSharedReadForwardsWithOffsetZero();
	TestSharedReadRange();
	TestSharedReadNoInit();
	TestCapacityClampsAboveFourGiB();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestRawFlash: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestRawFlash: all checks passed\n");
	return 0;
}
