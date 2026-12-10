#include <VHAL.h>
#include <Adapter/BLEAdapter.h>
#include <cstdio>


// Host tests of BLEAdapter::Uuid::FromString, which reads its hex digits through TextNumber's DigitValue. The checks run at
// compile time too, since FromString is constexpr.


namespace {


using Uuid = BLEAdapter::Uuid;


int failureCount = 0;


void ExpectTrue(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestBLEUuid.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define UUID_TRUE(condition) ExpectTrue((condition), #condition, __LINE__)


constexpr const char* batteryServiceText = "0000180F-0000-1000-8000-00805F9B34FB";
constexpr uint8 batteryServiceBytes[Uuid::maxSize] = {
	0x00, 0x00, 0x18, 0x0F, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0x80, 0x5F, 0x9B, 0x34, 0xFB
};


constexpr bool HasBytes(const Uuid& uuid, const uint8 (&expected)[Uuid::maxSize]) {
	if (uuid.size != Uuid::maxSize) {
		return false;
	}

	for (uint8 i = 0; i < Uuid::maxSize; i++) {
		if (uuid.bytes[i] != expected[i]) {
			return false;
		}
	}

	return true;
}


static_assert(HasBytes(Uuid::FromString(batteryServiceText), batteryServiceBytes));
static_assert(Uuid::FromString("0000180f-0000-1000-8000-00805f9b34fb") == Uuid::FromString(batteryServiceText));
static_assert(Uuid::FromString("0000180F00001000800000805F9B34FB") == Uuid::FromString(batteryServiceText));
static_assert(Uuid::FromString("0000180G-0000-1000-8000-00805F9B34FB").size == 0);


void TestTheDigitsGiveTheBytesInWrittenOrder() {
	UUID_TRUE(HasBytes(Uuid::FromString(batteryServiceText), batteryServiceBytes));
}


void TestLetterCaseAndDashesDoNotMatter() {
	Uuid upper = Uuid::FromString(batteryServiceText);
	UUID_TRUE(Uuid::FromString("0000180f-0000-1000-8000-00805f9b34fb") == upper);
	UUID_TRUE(Uuid::FromString("0000180F00001000800000805F9B34FB") == upper);
	UUID_TRUE(Uuid::FromString("-0000-180F-00001000800000805F9B34FB-") == upper);
}


void TestAnythingElseGivesAnEmptyUuid() {
	UUID_TRUE(Uuid::FromString(nullptr).size == 0);
	UUID_TRUE(Uuid::FromString("").size == 0);
	// A character that is not a hex digit, including one just past 'f' and 'F'.
	UUID_TRUE(Uuid::FromString("0000180G-0000-1000-8000-00805F9B34FB").size == 0);
	UUID_TRUE(Uuid::FromString("0000180g-0000-1000-8000-00805F9B34FB").size == 0);
	UUID_TRUE(Uuid::FromString("0000180F 0000-1000-8000-00805F9B34FB").size == 0);
	// 31 and 33 digits.
	UUID_TRUE(Uuid::FromString("0000180F-0000-1000-8000-00805F9B34F").size == 0);
	UUID_TRUE(Uuid::FromString("0000180F-0000-1000-8000-00805F9B34FB0").size == 0);
}


}


int main() {
	TestTheDigitsGiveTheBytesInWrittenOrder();
	TestLetterCaseAndDashesDoNotMatter();
	TestAnythingElseGivesAnEmptyUuid();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestBLEUuid: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestBLEUuid: all checks passed\n");
	return 0;
}
