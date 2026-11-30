#include <VHAL.h>
#include <Ens001Sim.h>
#include <cstdio>
#include <Adapter/Port/ENS/001/FLASHAdapter001.h>


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestFlashAdapter001.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(long long actual, long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestFlashAdapter001.cpp:%d: %s is %lld, expected %lld\n", line, expression, actual, expected);
	}
}


#define FLASH_EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)
#define FLASH_EQ(actual, expected) ExpectEqual(static_cast<long long>(actual), static_cast<long long>(expected), #actual, __LINE__)


void ResetRegisters() {
	simMtp = {};
}


// The default keys unlock the controller: the first key goes to the key register.
void TestDefaultUnlockIsAccepted() {
	ResetRegisters();
	FLASHAdapter001 flash(&simMtp, 48000000);

	FLASH_EXPECT(flash.Unlock() == ResultStatus::ok);
	FLASH_EQ(simMtp.MTP_KEYR, FLASHAdapter001::UnlockKey);
}


// The part has one key register. A second key has nowhere to go, so the unlock is refused with a status before any register is
// written, and the controller stays locked.
void TestSecondKeyIsRefused() {
	ResetRegisters();
	FLASHAdapter001 flash(&simMtp, 48000000);

	FLASH_EXPECT(flash.Unlock(FLASHAdapter001::UnlockKey, 0x12345678) == ResultStatus::notSupported);
	FLASH_EQ(simMtp.MTP_KEYR, 0);
	FLASH_EQ(simMtp.MTP_CR, 0);
}


}


int main() {
	TestDefaultUnlockIsAccepted();
	TestSecondKeyIsRefused();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestFlashAdapter001: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestFlashAdapter001: all checks passed\n");
	return 0;
}
