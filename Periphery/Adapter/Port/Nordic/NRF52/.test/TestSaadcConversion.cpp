#include <Adapter/Port/Nordic/NRF52/Helper/SaadcConversion.h>
#include <cstdio>


// Host tests of the SAADC conversion rules: the resolutions, the code range, the volts of a code per gain and reference, the reference
// of VDD/4, the acquisition time the hardware holds, and the oversampling count. Each check names the defect it covers.


namespace {


int failureCount = 0;


void ExpectEqual(long long actual, long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestSaadcConversion.cpp:%d: %s is %lld, expected %lld\n", line, expression, actual, expected);
	}
}


void ExpectTrue(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestSaadcConversion.cpp:%d: %s is false\n", line, expression);
	}
}


#define SC_EQ(actual, expected) ExpectEqual(static_cast<long long>(actual), static_cast<long long>(expected), #actual, __LINE__)
#define SC_TRUE(condition) ExpectTrue((condition), #condition, __LINE__)


constexpr SaadcConversion::GainFraction gainSixth { 1U, 6U };
constexpr SaadcConversion::GainFraction gainHalf { 1U, 2U };
constexpr SaadcConversion::GainFraction gainOne { 1U, 1U };
constexpr SaadcConversion::GainFraction gainTwo { 2U, 1U };
constexpr SaadcConversion::GainFraction gainFour { 4U, 1U };


// The resolutions the SAADC has, and the ones it does not (6 and 16 are the contract's values; the SAADC refuses them).
void CheckResolutions() {
	SC_TRUE(SaadcConversion::IsResolution(8));
	SC_TRUE(SaadcConversion::IsResolution(10));
	SC_TRUE(SaadcConversion::IsResolution(12));
	SC_TRUE(SaadcConversion::IsResolution(14));
	SC_TRUE(!SaadcConversion::IsResolution(6));
	SC_TRUE(!SaadcConversion::IsResolution(9));
	SC_TRUE(!SaadcConversion::IsResolution(16));
	SC_EQ(SaadcConversion::CodeCount(8), 256);
	SC_EQ(SaadcConversion::CodeCount(14), 16384);
}


// The full scale is the reference divided by the gain, so 0.6 V at gain 1/6 is 3.6 V. A code of half the count is half of it.
void CheckMillivolts() {
	SC_EQ(SaadcConversion::MillivoltsFromCode(0, 12, gainSixth, 600U), 0);
	SC_EQ(SaadcConversion::MillivoltsFromCode(2048, 12, gainSixth, 600U), 1800);
	SC_EQ(SaadcConversion::MillivoltsFromCode(4095, 12, gainSixth, 600U), 3599);
	SC_EQ(SaadcConversion::MillivoltsFromCode(2048, 12, gainOne, 600U), 300);
	SC_EQ(SaadcConversion::MillivoltsFromCode(512, 10, gainHalf, 600U), 600);
	SC_EQ(SaadcConversion::MillivoltsFromCode(512, 10, gainTwo, 600U), 150);
	SC_EQ(SaadcConversion::MillivoltsFromCode(8192, 14, gainFour, 600U), 75);
}


// A differential code is signed: the negative code gives the negative volts, with the same full scale.
void CheckSignedCodes() {
	SC_EQ(SaadcConversion::MillivoltsFromCode(-2048, 12, gainSixth, 600U), -1800);
	SC_EQ(SaadcConversion::MillivoltsFromCode(-1, 12, gainOne, 600U), 0);
	SC_EQ(SaadcConversion::MillivoltsFromCode(-8192, 14, gainFour, 600U), -75);
}


// The internal reference is 0.6 V whatever the supply. VDD/4 follows the supply: 3300 mV gives 825 mV.
void CheckReferences() {
	SC_EQ(SaadcConversion::ReferenceMillivolts(false, 3300U), 600);
	SC_EQ(SaadcConversion::ReferenceMillivolts(true, 3300U), 825);
	SC_EQ(SaadcConversion::MillivoltsFromCode(2048, 12, gainOne, SaadcConversion::ReferenceMillivolts(true, 3300U)), 412);
}


// The TACQ fields hold 3, 5, 10, 15, 20 and 40 us. The shortest at or above the request is set, and a request above 40 us gets 40 us.
void CheckSamplingTimes() {
	uint32 setNs = 0;
	SC_EQ(SaadcConversion::SamplingTimeIndex(0U, setNs), 0);
	SC_EQ(setNs, 3000);
	SC_EQ(SaadcConversion::SamplingTimeIndex(3000U, setNs), 0);
	SC_EQ(SaadcConversion::SamplingTimeIndex(3001U, setNs), 1);
	SC_EQ(setNs, 5000);
	SC_EQ(SaadcConversion::SamplingTimeIndex(12345U, setNs), 3);
	SC_EQ(setNs, 15000);
	SC_EQ(SaadcConversion::SamplingTimeIndex(40000U, setNs), 5);
	SC_EQ(SaadcConversion::SamplingTimeIndex(40001U, setNs), 5);
	SC_EQ(setNs, 40000);
}


// Bypass is one sample, and each level doubles the count up to 256 samples at level 8.
void CheckOversample() {
	SC_EQ(SaadcConversion::OversampleCount(0), 1);
	SC_EQ(SaadcConversion::OversampleCount(1), 2);
	SC_EQ(SaadcConversion::OversampleCount(4), 16);
	SC_EQ(SaadcConversion::OversampleCount(SaadcConversion::maxOversampleLevel), 256);
}


}


int main() {
	CheckResolutions();
	CheckMillivolts();
	CheckSignedCodes();
	CheckReferences();
	CheckSamplingTimes();
	CheckOversample();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestSaadcConversion: %d failure(s)\n", failureCount);
		return 1;
	}

	std::printf("TestSaadcConversion: all checks passed\n");
	return 0;
}
