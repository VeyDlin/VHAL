#include <VHAL.h>
#include <Ens001Sim.h>
#include <cstdio>
#include <Adapter/Port/ENS/001/TIMAdapter001.h>


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestTimAdapter001.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(long long actual, long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestTimAdapter001.cpp:%d: %s is %lld, expected %lld\n", line, expression, actual, expected);
	}
}


#define TIM_EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)
#define TIM_EQ(actual, expected) ExpectEqual(static_cast<long long>(actual), static_cast<long long>(expected), #actual, __LINE__)


void ResetRegisters() {
	simTimer0 = {};
	simSyscon = {};
}


// Exposes the prescaler the adapter has stored.
class TIMProbe : public TIMAdapter001 {
public:
	using TIMAdapter001::TIMAdapter001;

	uint32 StoredPrescaler() const {
		return parameters.prescaler;
	}
};


// The timer has no prescaler register: a zero prescaler is the only value it runs at, so zero is accepted.
void TestZeroPrescalerIsAccepted() {
	ResetRegisters();
	TIMProbe timer(CMSDK_TIMER0, 32000000);

	TIM_EXPECT(timer.SetPrescaler(0) == ResultStatus::ok);
	TIM_EQ(timer.StoredPrescaler(), 0);
}


// A non-zero prescaler cannot be applied, so it is refused with a status and the stored prescaler stays zero.
void TestNonZeroPrescalerIsRefused() {
	ResetRegisters();
	TIMProbe timer(CMSDK_TIMER0, 32000000);

	TIM_EXPECT(timer.SetPrescaler(1) == ResultStatus::notSupported);
	TIM_EQ(timer.StoredPrescaler(), 0);
}


}


int main() {
	TestZeroPrescalerIsAccepted();
	TestNonZeroPrescalerIsRefused();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestTimAdapter001: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestTimAdapter001: all checks passed\n");
	return 0;
}
