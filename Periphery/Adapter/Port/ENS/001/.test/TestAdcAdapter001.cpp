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


// Exposes SetRegularChannel, which the group configuration calls with ranks 1 and up.
class ADCProbe : public ADCAdapter001 {
public:
	using ADCAdapter001::ADCAdapter001;
	using ADCAdapter001::SetRegularChannel;
};


// A group of one channel in rank 1 starts with ok, and its sampling time is written to the register. 5 ns maps to the longest
// sampling time, 3 (five clocks).
void TestSingleChannelGroupConfigures() {
	ResetRegisters();
	ADCAdapter001 adc(&simAdc, 0);

	ADC_EXPECT(adc.ConfigRegularGroup({}, { { 3, 5 } }) == ResultStatus::ok);
	ADC_EQ(simAdc.ADC_SAMP_TIME, 3);
}


// Runs one read with the end-of-conversion flag set by the test, and returns the channel register that the read selected.
uint32 ReadSelectedChannel(ADCProbe &adc) {
	simAdc.ADC_SR = 1; // EOC_FLAG
	simAdc.ADC_DATA = 0;
	adc.Read<uint16>();
	return simAdc.ADC_CH_SEL;
}


// The converter has one regular rank, rank 1: a channel in that rank is selected and its sampling time is written.
void TestRankOneSelectsChannel() {
	ResetRegisters();
	ADCProbe adc(&simAdc, 0);

	Result<uint32> result = adc.SetRegularChannel({ 3, 5 }, 1);
	ADC_EXPECT(result.IsOk());
	ADC_EQ(simAdc.ADC_SAMP_TIME, 3);
	ADC_EQ(ReadSelectedChannel(adc), 3);
}


// The converter has no rank 2. A channel in rank 2 is refused with a status: it is not selected, so a read still selects the
// default channel 0, and its sampling time is not written.
void TestRankTwoIsRefused() {
	ResetRegisters();
	ADCProbe adc(&simAdc, 0);

	Result<uint32> result = adc.SetRegularChannel({ 3, 5 }, 2);
	ADC_EXPECT(result.IsErr());
	ADC_EXPECT(result.IsErr() && result.Error() == ResultStatus::notSupported);
	ADC_EQ(simAdc.ADC_SAMP_TIME, 0);
	ADC_EQ(ReadSelectedChannel(adc), 0);
}


}


int main() {
	TestSingleChannelGroupConfigures();
	TestRankOneSelectsChannel();
	TestRankTwoIsRefused();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestAdcAdapter001: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestAdcAdapter001: all checks passed\n");
	return 0;
}
