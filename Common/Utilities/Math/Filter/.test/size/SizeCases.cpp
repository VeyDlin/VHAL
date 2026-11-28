#include <Utilities/DataTypes.h>
#include <Utilities/Math/ConstexprMath.h>
#include <Utilities/Math/Filter/Biquad.h>
#include <Utilities/Math/Filter/MedianFilter.h>
#include <Utilities/Math/Filter/MovingAverage.h>
#include <Utilities/Math/Signal/DeadZone.h>
#include <Utilities/Math/Signal/TimeProportional.h>
#include <cstddef>


// One program per case: SIZE_CASE selects the section or filter, and SIZE_IQ = 1 selects the IQ sample type (the float cases use float).
// Every case runs the same loop over the buffer: the sample is converted, passed through the case, and its bits are summed. The baseline
// (case 0) is the loop with the case replaced by the identity, so the difference is the case's own code and state. The state is static
// and so counted as RAM (data plus bss). Every design that is constant is computed at compile time in double (ExactCoefficients), except
// the run-time designs of cases 4 and 5, which take the cut-off from a volatile value and compute in the setup type.


#ifndef SIZE_CASE
#error "SIZE_CASE must be defined"
#endif

#ifndef SIZE_IQ
#define SIZE_IQ 0
#endif


namespace {


#if SIZE_IQ
using Sample = IQ<24>;

Sample FromByte(uint8 value) {
	return Sample::FromRaw(static_cast<int32>(value) << 16);
}

uint64 Bits(Sample value) {
	return static_cast<uint32>(value.raw);
}
#else
using Sample = float;

Sample FromByte(uint8 value) {
	return static_cast<float>(value) * 0.00390625f;
}

uint64 Bits(Sample value) {
	return static_cast<uint32>(static_cast<int32>(value * 1024.0f));
}
#endif


// The reference design of the direct-form II case: a low-pass of 100 Hz at 1 kHz, Q = 1/sqrt(2), from the RBJ formulas with the
// pre-warped tangent (constant expression).
constexpr BiquadCoefficients<float> DirectFormLowPass() {
	constexpr double pi = 3.14159265358979323846;
	double k = ConstexprMath::Tangent(pi * 100.0 / 1000.0);
	double kSquared = k * k;
	double norm = 1.0 / (1.0 + k * 1.41421356237309504880 + kSquared);
	BiquadCoefficients<float> result;
	result.b0 = static_cast<float>(kSquared * norm);
	result.b1 = static_cast<float>(2.0 * kSquared * norm);
	result.b2 = static_cast<float>(kSquared * norm);
	result.a1 = static_cast<float>(2.0 * (kSquared - 1.0) * norm);
	result.a2 = static_cast<float>((1.0 - k * 1.41421356237309504880 + kSquared) * norm);
	return result;
}


#if SIZE_CASE == 1 || SIZE_CASE == 3
constexpr BiquadDetail::Section<Sample, Sample> kSection = BiquadDesign<Sample>()
	.LowPass()
	.CutoffHz(100.0)
	.SampleHz(1000.0)
	.Quality(0.70710678)
	.ExactCoefficients();

Biquad<Sample> section;

void Setup() {
	section.Set(kSection);
}

Sample Process(Sample value) {
	return section.Process(value);
}
#elif SIZE_CASE == 2
constexpr BiquadCoefficients<float> kDirectForm = DirectFormLowPass();

struct DirectFormState {
	float w1 = 0.0f;
	float w2 = 0.0f;
};

DirectFormState directFormState;

void Setup() {
}

Sample Process(Sample value) {
	float y = kDirectForm.b0 * value + directFormState.w1;
	directFormState.w1 = kDirectForm.b1 * value - kDirectForm.a1 * y + directFormState.w2;
	directFormState.w2 = kDirectForm.b2 * value - kDirectForm.a2 * y;
	return y;
}
#elif SIZE_CASE == 4
volatile double runCutoff = 100.0;

Biquad<float> runTimeSection;

void Setup() {
	runTimeSection.Set(BiquadDesign<float>().LowPass().CutoffHz(runCutoff).SampleHz(1000.0).Quality(0.70710678).Coefficients());
}

Sample Process(Sample value) {
	return runTimeSection.Process(value);
}
#elif SIZE_CASE == 5
volatile double runCutoff = 100.0;

Biquad<float> runTimeSection;

void Setup() {
	runTimeSection.Set(BiquadDesign<float>().Peaking().CutoffHz(runCutoff).SampleHz(1000.0).Quality(1.0).GainDb(6.0).Coefficients());
}

Sample Process(Sample value) {
	return runTimeSection.Process(value);
}
#elif SIZE_CASE == 6 || SIZE_CASE == 11
MedianFilter<Sample, 5> median;

void Setup() {
}

Sample Process(Sample value) {
	return median.Process(value);
}
#elif SIZE_CASE == 7 || SIZE_CASE == 8
MovingAverage<Sample, 8> average;

void Setup() {
}

Sample Process(Sample value) {
	return average.Process(value);
}
#elif SIZE_CASE == 9
void Setup() {
}

Sample Process(Sample value) {
	return DeadZone<Sample>(value, Sample(-0.5), Sample(0.5));
}
#elif SIZE_CASE == 10 || SIZE_CASE == 12
TimeProportional<Sample, 100> output;

void Setup() {
}

Sample Process(Sample value) {
	return output.Tick(value) ? Sample(1) : Sample(0);
}
#else
void Setup() {
}

Sample Process(Sample value) {
	return value;
}
#endif


}


uint64 SizeRun(const uint8* data, std::size_t length) {
	Setup();
	uint64 sum = 0;
	for (std::size_t index = 0; index < length; ++index) {
		sum += Bits(Process(FromByte(data[index])));
	}
	return sum;
}
