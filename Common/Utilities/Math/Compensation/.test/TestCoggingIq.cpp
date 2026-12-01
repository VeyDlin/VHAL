#include <Utilities/Math/Compensation/Cogging/Cogging.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/Simulation/Angles.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <cmath>
#include <cstddef>
#include <limits>


// Host tests of the anti-cogging table in IQ<20>: the values are torques in N m, so IQ<20> holds magnitudes up to 2048 N m (2^31 raw
// values at 2^-20 each). The interpolation is exact on values with a dyadic fraction, the learning converges to the declared profile
// within the bound of the learning test, and the refusals keep the table: a value that does not fit, a difference that does not fit
// in a learning visit, and a mean removal whose result does not fit.
namespace {


using Value = IQ<20>;


// Four points over one turn, no learning.
using Table4 = Compensation::Cogging<+[] {
	return Compensation::CoggingBuilder<Value>().Points(4).Table();
}>;


// Four points with the learning mode: gain 0.5 per visit, run speed 0.5 turns/s.
using Learn4 = Compensation::Cogging<+[] {
	return Compensation::CoggingBuilder<Value>().Points(4).Table().Learning(0.5, 0.5);
}>;


bool Near(double value, double expected, double tolerance) {
	return std::fabs(value - expected) <= tolerance;
}


}


int main() {
	// The table entries are the points, and the interpolation between them is exact for the dyadic fractions used here: a quarter
	// turn is one point, an eighth is the midpoint of a segment, and the wrap adds or removes one turn.
	{
		Table4 table;
		VHAL_CHECK(table.SetPoint(0, 0.0f) == ResultStatus::ok);
		VHAL_CHECK(table.SetPoint(1, 1.0f) == ResultStatus::ok);
		VHAL_CHECK(table.SetPoint(2, 2.0f) == ResultStatus::ok);
		VHAL_CHECK(table.SetPoint(3, 3.0f) == ResultStatus::ok);

		VHAL_CHECK(table.Torque(Value::FromFloat(0.0f)).ToFloat() == 0.0f);
		VHAL_CHECK(table.Torque(Value::FromFloat(0.25f)).ToFloat() == 1.0f);
		VHAL_CHECK(table.Torque(Value::FromFloat(0.5f)).ToFloat() == 2.0f);
		VHAL_CHECK(table.Torque(Value::FromFloat(0.75f)).ToFloat() == 3.0f);

		VHAL_CHECK(table.Torque(Value::FromFloat(0.125f)).ToFloat() == 0.5f);
		VHAL_CHECK(table.Torque(Value::FromFloat(0.875f)).ToFloat() == 1.5f);

		VHAL_CHECK(table.Torque(Value::FromFloat(1.125f)).ToFloat() == 0.5f);
		VHAL_CHECK(table.Torque(Value::FromFloat(-0.875f)).ToFloat() == 0.5f);
	}

	// The refusing setter: an index out of range and a NaN are invalidParameter; an infinite value and a value that does not fit IQ<20>
	// (2048 N m and above) are outOfRange; a negative value of -2048 N m fits and is kept. A refused value leaves the old one.
	{
		Table4 table;
		VHAL_CHECK(table.SetPoint(1, 1.0f) == ResultStatus::ok);
		VHAL_CHECK(table.SetPoint(4, 5.0f) == ResultStatus::invalidParameter);
		VHAL_CHECK(table.SetPoint(1, std::numeric_limits<float>::quiet_NaN()) == ResultStatus::invalidParameter);
		VHAL_CHECK(table.SetPoint(1, std::numeric_limits<float>::infinity()) == ResultStatus::outOfRange);
		VHAL_CHECK(table.SetPoint(1, 2048.0f) == ResultStatus::outOfRange);
		VHAL_CHECK(table.Torque(Value::FromFloat(0.25f)).ToFloat() == 1.0f);

		VHAL_CHECK(table.SetPoint(1, -2048.0f) == ResultStatus::ok);
		VHAL_CHECK(table.Torque(Value::FromFloat(0.25f)).ToFloat() == -2048.0f);
	}

	// Learning: a refused visit before the learning starts, the run speed, and the converged table after the mean removal.
	{
		Learn4 table;
		VHAL_CHECK(table.Learn(Value::FromFloat(0.0f), Value::FromFloat(5.0f)) == ResultStatus::notReady);
		VHAL_CHECK(table.RunSpeed().ToFloat() == 0.5f);
		VHAL_CHECK(table.StartLearning() == ResultStatus::ok);

		// The learning profile is the one of TestCogging: target k = 0.7 + 0.2 sin(2 pi 3 k / 4), in N m, with the constant 0.7 standing
		// for the offset the table must remove. Each target is held at its cell for 20 visits.
		//
		// The bound, derived before the run. The transient of one cell is 0.9 * 0.5^20, about 0.9 LSB at 2^-20 (LSB = 9.5e-7 N m). Each
		// visit rounds its product once, by at most half an LSB, and the target is rounded to the grid, by at most half an LSB. With gain
		// 0.5 the error obeys e' = 0.5 e + r, |r| <= 0.5 + 0.5 LSB, so the steady error is at most 2 LSB. The mean removal adds at most
		// the largest error of the table again and one LSB of rounding. So each entry is within 2 * (0.9 + 2) LSB + 1 LSB, about 7 LSB,
		// about 6.7e-6 N m, and the bound is 1e-5 N m.
		constexpr int visits = 20;
		double targets[4] = {0.0, 0.0, 0.0, 0.0};

		for (int k = 0; k < 4; k++) {
			targets[k] = 0.7 + 0.2 * std::sin(Simulation::TwoPi<double>() * 3.0 * static_cast<double>(k) / 4.0);
		}

		for (int visit = 0; visit < visits; visit++) {
			for (int k = 0; k < 4; k++) {
				const Value angle = Value::FromFloat(static_cast<float>(k) / 4.0f);
				const Value measured = Value::FromFloat(static_cast<float>(targets[k]));

				VHAL_CHECK(table.Learn(angle, measured) == ResultStatus::ok);
			}
		}

		VHAL_CHECK(table.StopLearning() == ResultStatus::ok);

		for (int k = 0; k < 4; k++) {
			const double expected = targets[k] - 0.7;
			const double actual = static_cast<double>(table.Torque(Value::FromFloat(static_cast<float>(k) / 4.0f)).ToFloat());

			VHAL_CHECK(Near(actual, expected, 1.0e-5));
		}

		VHAL_CHECK(table.Learn(Value::FromFloat(0.0f), Value::FromFloat(5.0f)) == ResultStatus::notReady);
	}

	// A learning visit whose difference does not fit IQ<20> is refused with outOfRange, and the cell keeps its value: the difference
	// 1500 - (-1500) is 3000 N m, above the 2048 N m range. A visit whose difference fits is applied in full.
	{
		Learn4 table;
		VHAL_CHECK(table.SetPoint(0, 1500.0f) == ResultStatus::ok);
		VHAL_CHECK(table.StartLearning() == ResultStatus::ok);

		VHAL_CHECK(table.Learn(Value::FromFloat(0.0f), Value::FromFloat(-1500.0f)) == ResultStatus::outOfRange);
		VHAL_CHECK(table.Torque(Value::FromFloat(0.0f)).ToFloat() == 1500.0f);

		// The difference is -100 N m, and the gain 0.5 moves the cell by -50 N m: 1450 N m exactly.
		VHAL_CHECK(table.Learn(Value::FromFloat(0.0f), Value::FromFloat(1400.0f)) == ResultStatus::ok);
		VHAL_CHECK(table.Torque(Value::FromFloat(0.0f)).ToFloat() == 1450.0f);
	}

	// The mean removal: the sum of the table is 3000 N m, which is 3.1e9 raw values and does not fit a 32-bit sum, so the mean is taken
	// in 64 bits. The mean is 750 N m; the entry 1500 - 750 fits, and -1500 - 750 does not. The refusal keeps the table and the learning.
	{
		Learn4 table;
		VHAL_CHECK(table.SetPoint(0, 1500.0f) == ResultStatus::ok);
		VHAL_CHECK(table.SetPoint(1, 1500.0f) == ResultStatus::ok);
		VHAL_CHECK(table.SetPoint(2, 1500.0f) == ResultStatus::ok);
		VHAL_CHECK(table.SetPoint(3, -1500.0f) == ResultStatus::ok);
		VHAL_CHECK(table.StartLearning() == ResultStatus::ok);

		VHAL_CHECK(table.StopLearning() == ResultStatus::outOfRange);
		VHAL_CHECK(table.Torque(Value::FromFloat(0.0f)).ToFloat() == 1500.0f);
		VHAL_CHECK(table.Torque(Value::FromFloat(0.75f)).ToFloat() == -1500.0f);

		// Still learning: a visit is accepted, and the learning stops on the next StopLearning with the table as it is.
		VHAL_CHECK(table.Learn(Value::FromFloat(0.0f), Value::FromFloat(1500.0f)) == ResultStatus::ok);
	}

	return VhalCheck::Finish("TestCoggingIq");
}
