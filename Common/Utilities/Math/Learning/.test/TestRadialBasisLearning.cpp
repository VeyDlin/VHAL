#include <VHAL.h>
#include <Utilities/Math/Learning/RadialBasisNetwork.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <cmath>
#include <cstdint>
#include <limits>


// Host tests of the learning law of the radial-basis network: one step against the closed form, the refusals of the gain and the weight
// bound, the freeze, the clamp, and a two-dimensional step. The reference is double, with the Gaussian of the distance.
//
// The law is w_i <- w_i + Ts gamma phi_i(x) e, with Ts = 1 / 1000 and gamma = 0.5 (rate = 5e-4). The reference of one step from zero
// weights, then the output at a second input x1, is rate e sum_i phi_i(x0) phi_i(x1).
//
// Bounds, derived before the run:
// - Float, one dimension (4 centres on [-1, 1], h = s = 2/3): each basis value is within 5e-6 of its reference (TestRadialBasisValues,
//   the float bound). A product of two basis values is then within 1e-5 (each factor is at most 1). The four terms of the sum are within
//   4e-5, times the rate and e = 1 gives 2e-8. The float rounding of the step and the sum adds about 1e-10. The bound is 3e-8.
// - Float, the weight bound: after a step that clamps every weight to W (|W| = 0.01 or 0.005, each basis value at most 1), the output
//   at x is the sum of W phi_i(x). Its error is at most 4 |W| times the basis error 5e-6, so 2e-7 for |W| = 0.01 and 1e-7 for 0.005.
//   The float rounding of the sum adds about 1e-9, so the derived bound is 2e-7 + 1e-9 = 2.01e-7 for both checks.
// - Float, two dimensions (3 by 3 on [-1, 1]^2, h = s = 1): a basis value is within 1e-5 of its reference (TestRadialBasisValues). A
//   product of two is within 2e-5. Nine terms times the rate give 9e-8, bound 1e-7.
// - IQ24, one dimension (the same grid, the reference at the input the network receives): the weights are rounded to IQ24 when the step
//   is stored (each weight 0.5 LSB, 3e-8, with phi <= 1, so 1.2e-7 for four weights), the output's four products round 0.5 LSB each
//   (1.2e-7) and its sums are exact, and the basis error (2e-6 per value, TestRadialBasisValues) times the rate 5e-4 and the sum of
//   four products gives 1e-8. The bound is 4e-7.


namespace {


// The Gaussian of the reference, in double.
double Gaussian(double x, double centre, double width) {
	double d = x - centre;
	return std::exp(-d * d / (2.0 * width * width));
}


// The learning step of the one-dimensional float network: four centres on [-1, 1], gain 0.5, 1000 Hz.
using FloatLearn = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<float>()
		.Centres(4, -1.0f, 1.0f)
		.Learning(0.5f)
		.FixedRate(1000);
}>;


// The same network with the freeze.
using FloatFrozen = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<float>()
		.Centres(4, -1.0f, 1.0f)
		.Learning(0.5f)
		.FixedRate(1000)
		.Freezable();
}>;


// The same network with a weight bound of 0.01.
using FloatBounded = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<float>()
		.Centres(4, -1.0f, 1.0f)
		.Learning(0.5f)
		.FixedRate(1000)
		.WeightBound(0.01f);
}>;


// A two-dimensional float grid of 3 by 3 centres on [-1, 1]^2, with the learning law.
using FloatGridLearn = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<float>()
		.Centres(3, 3, -1.0f, 1.0f, -1.0f, 1.0f)
		.Learning(0.5f)
		.FixedRate(1000);
}>;


// The IQ24 network of the four centres on [-1, 1] with the learning law: an IQ network needs the weight bound, here 1.
using IQLearn = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<IQ<24>>()
		.Centres(4, -1.0f, 1.0f)
		.Learning(0.5f)
		.FixedRate(1000)
		.WeightBound(1.0f);
}>;


// The smallest network: four centres on one axis, float, with no learning, no weight bound and no freeze. Its three modules that are not
// chosen take no space, so the network is its four weights and its output.
using SmallestFloat = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<float>()
		.Centres(4, -1.0f, 1.0f);
}>;


// The IQ24 network with the gain 200 at 1000 Hz: the setup type keeps the gain, so the step 0.2 is valid.
using IQWideGain = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<IQ<24>>()
		.Centres(4, -1.0f, 1.0f)
		.Learning(200.0f)
		.FixedRate(1000)
		.WeightBound(1.0f);
}>;


// The IQ24 input as a double, as the network receives it.
double IQInputOf(float x) {
	return static_cast<double>(static_cast<float>(IQ<24>::FromFloat(x)));
}


// The centre of the i-th of the four centres on [-1, 1], and the width of the grid (the spacing 2/3).
double CentreOf(int index) {
	return -1.0 + static_cast<double>(index) * (2.0 / 3.0);
}


// One step from zero weights with the feedback term 1 at x0, then the output at x1 against rate * sum_i phi_i(x0) phi_i(x1).
template<typename Network>
void CheckOneStep1D(Network& network, double rate, float x0, float x1, double bound) {
	network.Update(x0);
	network.Learn(1.0f);
	network.Update(x1);
	double expected = 0.0;
	for (int i = 0; i < 4; ++i) {
		expected += rate * Gaussian(static_cast<double>(x0), CentreOf(i), 2.0 / 3.0) * Gaussian(static_cast<double>(x1), CentreOf(i), 2.0 / 3.0);
	}
	VHAL_CHECK(std::fabs(static_cast<double>(network.Output()) - expected) <= bound);
}


// The step of the learning law against the closed form, from zero weights, with the gain 0.5 and 1000 Hz.
void CheckFloatLearnStep() {
	FloatLearn network;
	CheckOneStep1D(network, 0.5 / 1000.0, 0.25f, -0.4f, 3e-8);
}


// The refused gains keep the old step: the closed form still holds with the gain 0.5 afterwards.
void CheckLearningRateRefusals() {
	FloatLearn network;
	VHAL_CHECK(network.SetLearningRate(2000.0f) == ResultStatus::invalidParameter);
	VHAL_CHECK(network.SetLearningRate(-1.0f) == ResultStatus::invalidParameter);
	VHAL_CHECK(network.SetLearningRate(std::numeric_limits<double>::quiet_NaN()) == ResultStatus::invalidParameter);
	VHAL_CHECK(network.SetLearningRate(1e300) == ResultStatus::outOfRange);
	CheckOneStep1D(network, 0.5 / 1000.0, 0.25f, -0.4f, 3e-8);
}


// A accepted gain replaces the old step: 0.25 gives the closed form with that rate.
void CheckLearningRateAccepted() {
	FloatLearn network;
	VHAL_CHECK(network.SetLearningRate(0.25f) == ResultStatus::ok);
	CheckOneStep1D(network, 0.25 / 1000.0, 0.25f, -0.4f, 3e-8);
}


// A frozen network keeps its weights for any feedback term, and learns again after it is thawed.
void CheckFreeze() {
	FloatFrozen network;
	network.Update(0.25f);
	network.Learn(1.0f);
	network.Update(-0.4f);
	const float before = network.Output();

	network.SetFrozen(true);
	network.Update(0.25f);
	for (int k = 0; k < 10; ++k) {
		network.Learn(1000.0f);
	}
	network.Update(-0.4f);
	VHAL_CHECK(network.Output() == before);

	network.SetFrozen(false);
	network.Update(0.25f);
	network.Learn(1000.0f);
	network.Update(-0.4f);
	VHAL_CHECK(network.Output() != before);
}


// A non-finite feedback term, or a basis of a NaN input, is ignored: the weights hold, and the output stays finite. Reset restores the
// configured weights, so a network that was fed a NaN can be put back in service.
void CheckNonFiniteLearning() {
	FloatLearn network;
	network.Update(0.25f);
	network.Learn(std::numeric_limits<float>::quiet_NaN());
	network.Learn(std::numeric_limits<float>::infinity());
	network.Update(-0.4f);
	VHAL_CHECK(network.Output() == 0.0f);

	network.Update(std::numeric_limits<float>::quiet_NaN());
	network.Learn(1.0f);
	network.Update(-0.4f);
	VHAL_CHECK(std::isfinite(network.Output()));
	VHAL_CHECK(network.Output() == 0.0f);

	network.Update(0.25f);
	network.Learn(1.0f);
	network.Reset();
	network.Update(-0.4f);
	VHAL_CHECK(network.Output() == 0.0f);
}


// The weight bound: a step that would move the weights past 0.01 clamps them to it, and a negative step clamps them to -0.005 after
// the bound is lowered. The output is the sum of the clamped weights times the basis.
void CheckWeightBound() {
	FloatBounded network;
	network.Update(0.25f);
	network.Learn(1.0e6f);
	network.Update(-0.4f);
	double expected = 0.0;
	for (int i = 0; i < 4; ++i) {
		expected += 0.01 * Gaussian(-0.4, CentreOf(i), 2.0 / 3.0);
	}
	VHAL_CHECK(std::fabs(static_cast<double>(network.Output()) - expected) <= 2.01e-7);

	VHAL_CHECK(network.SetWeight(0, 0.02f) == ResultStatus::outOfRange);
	VHAL_CHECK(network.SetWeightBound(-1.0f) == ResultStatus::invalidParameter);
	VHAL_CHECK(network.SetWeightBound(1e38f) == ResultStatus::outOfRange);
	VHAL_CHECK(network.SetWeightBound(0.005f) == ResultStatus::ok);

	network.Update(0.25f);
	network.Learn(-1.0e6f);
	network.Update(-0.4f);
	expected = 0.0;
	for (int i = 0; i < 4; ++i) {
		expected -= 0.005 * Gaussian(-0.4, CentreOf(i), 2.0 / 3.0);
	}
	VHAL_CHECK(std::fabs(static_cast<double>(network.Output()) - expected) <= 2.01e-7);
}


// The IQ24 step against the closed form at the input the network receives: from zero weights, the feedback term 1 at x0, then the output
// at x1 against rate * sum_i phi_i(x0) phi_i(x1) (the bound of the header comment: 4e-7).
void CheckIQLearnStep() {
	IQLearn network;
	const double x0 = IQInputOf(0.25f);
	const double x1 = IQInputOf(-0.4f);
	network.Update(IQ<24>::FromFloat(0.25f));
	network.Learn(IQ<24>::FromFloat(1.0f));
	network.Update(IQ<24>::FromFloat(-0.4f));

	double expected = 0.0;
	const double rate = 0.5 / 1000.0;
	for (int i = 0; i < 4; ++i) {
		double centre = -1.0 + static_cast<double>(i) * (2.0 / 3.0);
		expected += rate * Gaussian(x0, centre, 2.0 / 3.0) * Gaussian(x1, centre, 2.0 / 3.0);
	}
	double output = static_cast<double>(static_cast<float>(network.Output()));
	VHAL_CHECK(std::fabs(output - expected) <= 4e-7);
}


// The IQ24 gain is kept in the setup type, so a gain above the range of IQ24 is valid when its step fits: 200 at 1000 Hz is the step 0.2,
// and 0.2 times the four centres is below 2. The step 1000 of the gain 1e6 does not fit and is refused, and the old step is kept.
void CheckIQGainRange() {
	IQWideGain network;
	VHAL_CHECK(network.SetLearningRate(200.0f) == ResultStatus::ok);
	VHAL_CHECK(network.SetLearningRate(1.0e6f) == ResultStatus::outOfRange);
	VHAL_CHECK(network.SetLearningRate(0.5f) == ResultStatus::ok);
}


// An IQ24 weight of 2 is above the range where a float sum has an LSB grid finer than the raw one, so the update must be formed in raw
// units. The step is 1e-7 (1.68 LSB) at the basis 1 of the centre at the input and 0 at the other centre (its basis is below one LSB), so
// the weight moves by exactly 2 LSB: 2 + 2^-23 in raw units 2^25 + 2.
using IQLargeWeight = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<IQ<24>>()
		.Centres(2, -1.0f, 1.0f)
		.Width(0.2f)
		.Learning(0.0001f)
		.FixedRate(1000)
		.WeightBound(4.0f);
}>;


void CheckIQStepAboveOne() {
	IQLargeWeight network;
	VHAL_CHECK(network.SetWeight(0, 2.0f) == ResultStatus::ok);
	VHAL_CHECK(network.SetWeight(1, 2.0f) == ResultStatus::ok);
	network.Update(IQ<24>::FromFloat(-1.0f));
	network.Learn(IQ<24>::FromFloat(1.0f));
	network.Update(IQ<24>::FromFloat(-1.0f));
	VHAL_CHECK(network.Output().raw == (int32(2) << 24) + 2);
}


// The refusals of an IQ network: a step that does not fit keeps the old step, a step with N step at or above 2 is invalidParameter, and
// a weight bound with N W above the range of IQ24 (N = 4, so W above 32) is outOfRange. The old bound and weight are kept.
void CheckIQRefusals() {
	IQLearn network;
	VHAL_CHECK(network.SetLearningRate(1.0e6f) == ResultStatus::outOfRange);
	VHAL_CHECK(network.SetLearningRate(2000.0f) == ResultStatus::invalidParameter);
	VHAL_CHECK(network.SetLearningRate(0.5f) == ResultStatus::ok);
	VHAL_CHECK(network.SetWeightBound(-1.0f) == ResultStatus::invalidParameter);
	VHAL_CHECK(network.SetWeightBound(50.0f) == ResultStatus::outOfRange);
	VHAL_CHECK(network.SetWeightBound(1.0f) == ResultStatus::ok);
	VHAL_CHECK(network.SetWeight(0, 2.0f) == ResultStatus::outOfRange);
	VHAL_CHECK(network.SetWeight(0, 0.5f) == ResultStatus::ok);
}


// The two-dimensional step against the closed form of the tensor basis, with 9 pairs.
void CheckTwoDimensionalStep() {
	FloatGridLearn network;
	network.Update(0.5f, -0.25f);
	network.Learn(1.0f);
	network.Update(-0.5f, 0.75f);

	double expected = 0.0;
	const double rate = 0.5 / 1000.0;
	for (int i = 0; i < 3; ++i) {
		for (int j = 0; j < 3; ++j) {
			double centreX = -1.0 + static_cast<double>(i);
			double centreY = -1.0 + static_cast<double>(j);
			double phi0 = Gaussian(0.5, centreX, 1.0) * Gaussian(-0.25, centreY, 1.0);
			double phi1 = Gaussian(-0.5, centreX, 1.0) * Gaussian(0.75, centreY, 1.0);
			expected += rate * phi0 * phi1;
		}
	}
	VHAL_CHECK(std::fabs(static_cast<double>(network.Output()) - expected) <= 1e-7);
}


}


int main() {
	CheckFloatLearnStep();
	CheckLearningRateRefusals();
	CheckLearningRateAccepted();
	CheckFreeze();
	CheckNonFiniteLearning();
	CheckWeightBound();
	CheckTwoDimensionalStep();
	CheckIQLearnStep();
	CheckIQGainRange();
	CheckIQStepAboveOne();
	CheckIQRefusals();
	VHAL_CHECK(sizeof(SmallestFloat) == 4 * sizeof(float) + sizeof(float));
	return VhalCheck::Finish("TestRadialBasisLearning");
}
