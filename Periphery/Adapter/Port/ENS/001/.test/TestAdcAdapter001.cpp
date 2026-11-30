#include <VHAL.h>
#include <Ens001Sim.h>
#include <cstdio>
#include <Adapter/Port/ENS/001/ADCAdapter001.h>


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestAdcAdapter001.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(long long actual, long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestAdcAdapter001.cpp:%d: %s is %lld, expected %lld\n", line, expression, actual, expected);
	}
}


#define ADC_EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)
#define ADC_EQ(actual, expected) ExpectEqual(static_cast<long long>(actual), static_cast<long long>(expected), #actual, __LINE__)


void ResetRegisters() {
	simAdc = {};
	simSyscon = {};
}


// A group of one channel in rank 1 starts with ok, and its sampling time is written to the register. 5 ns maps to the longest
// sampling time, 3 (five clocks).
void TestSingleChannelGroupConfigures() {
	ResetRegisters();
	ADCAdapter001 adc(&simAdc, 0);

	ADC_EXPECT(adc.ConfigRegularGroup({}, { { 3, 5 } }) == ResultStatus::ok);
	ADC_EQ(simAdc.ADC_SAMP_TIME, 3);
}


}


int main() {
	TestSingleChannelGroupConfigures();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestAdcAdapter001: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestAdcAdapter001: all checks passed\n");
	return 0;
}
