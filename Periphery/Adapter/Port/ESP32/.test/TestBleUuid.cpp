#include <VHAL.h>
#include <Adapter/BleAdapter.h>
#include <cstdio>


// Host tests of BleAdapter::Uuid::FromString, which reads its hex digits through TextNumber's DigitValue. The checks run at
// compile time too, since FromString is constexpr.


namespace {


using Uuid = BleAdapter::Uuid;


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

// The literal form: a text of 32 hex digits, or exactly 4 for a 16-bit UUID. A text that is not one is a compile error (see
// BuilderErrors).
static_assert(HasBytes(Uuid("0000180F-0000-1000-8000-00805F9B34FB"), batteryServiceBytes));
static_assert(Uuid("0000180F-0000-1000-8000-00805F9B34FB") == Uuid::FromString(batteryServiceText));
static_assert(Uuid("2A6E").size == 2);
static_assert(Uuid("2A6E").bytes[0] == 0x2A);
static_assert(Uuid("2A6E").bytes[1] == 0x6E);
static_assert(Uuid("2A6E") == Uuid(0x2A6E));
static_assert(Uuid("2a6e") == Uuid(0x2A6E));
static_assert(Uuid("2A-6E") == Uuid(0x2A6E));
static_assert(Uuid("0000180F00001000800000805F9B34FB") == Uuid::FromString(batteryServiceText));


void TestTheDigitsGiveTheBytesInWrittenOrder() {
	UUID_TRUE(HasBytes(Uuid::FromString(batteryServiceText), batteryServiceBytes));
}


// The literal and FromString give the same bytes, checked one byte at a time, at run time as well.
void TestLiteralMatchesFromStringByteByByte() {
	const Uuid literal = "0000180F-0000-1000-8000-00805F9B34FB";
	const Uuid parsed = Uuid::FromString(batteryServiceText);
	UUID_TRUE(literal.size == parsed.size);
	for (uint8 i = 0; i < Uuid::maxSize; i++) {
		UUID_TRUE(literal.bytes[i] == parsed.bytes[i]);
	}
}


// A 4-digit literal is a 16-bit UUID, and it equals the number form.
void TestFourDigitLiteralIsTheShortUuid() {
	const Uuid literal = "2A6E";
	UUID_TRUE(literal.size == 2);
	UUID_TRUE(literal.bytes[0] == 0x2A);
	UUID_TRUE(literal.bytes[1] == 0x6E);
	UUID_TRUE(literal == Uuid(0x2A6E));
	UUID_TRUE(Uuid("2A6E-") == Uuid(0x2A6E));
}


// FromString keeps its meaning: only 32 digits are a UUID, so a 4-digit text at run time is an empty UUID.
void TestFromStringStillRefusesFourDigits() {
	UUID_TRUE(Uuid::FromString("2A6E").size == 0);
	UUID_TRUE(!Uuid::FromString("2A6E").IsValid());
}


// The number forms, which keep their meaning: 0 is the 16-bit UUID 0x0000, and a uint16 variable is a 16-bit UUID.
void TestNumberFormsAreUnchanged() {
	const Uuid zero(0);
	UUID_TRUE(zero.size == 2);
	UUID_TRUE(zero.bytes[0] == 0 && zero.bytes[1] == 0);

	const uint16 variable = 0x2A6E;
	UUID_TRUE(Uuid(variable) == Uuid(0x2A6E));
	UUID_TRUE(Uuid(variable).size == 2);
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
	TestLiteralMatchesFromStringByteByByte();
	TestFourDigitLiteralIsTheShortUuid();
	TestFromStringStillRefusesFourDigits();
	TestNumberFormsAreUnchanged();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestBLEUuid: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestBLEUuid: all checks passed\n");
	return 0;
}
