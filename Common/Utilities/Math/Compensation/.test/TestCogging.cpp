#include <Utilities/Math/Compensation/Cogging/Cogging.h>
#include <Utilities/Math/Simulation/Angles.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <cmath>
#include <cstddef>
#include <limits>


// Host tests of the anti-cogging table: the linear interpolation between the points over one turn, the wrap of the angle, the
// refusing setter, and the learning mode. The learning test profile is a declared harmonic test input, not a motor's cogging: the
// target of each cell is 0.7 N m + 0.2 N m sin(2 pi 3 k / 4), where the constant 0.7 stands for the offset the table must remove.
namespace {


// Four points over one turn, no learning.
using Table4 = Compensation::Cogging<+[] {
	return Compensation::CoggingBuilder<double>().Points(4).Table();
}>;


// Four points with the learning mode: gain 0.5 per visit, run speed 0.5 turns/s.
using Learn4 = Compensation::Cogging<+[] {
	return Compensation::CoggingBuilder<double>().Points(4).Table().Learning(0.5, 0.5);
}>;


bool Near(double value, double expected, double tolerance) {
	return std::fabs(value - expected) <= tolerance;
}


}


int main() {
	// The table entries at k/4 turns are the points, exactly.
	{
		Table4 table;
		VHAL_CHECK(table.SetPoint(0, 0.0) == ResultStatus::ok);
		VHAL_CHECK(table.SetPoint(1, 1.0) == ResultStatus::ok);
		VHAL_CHECK(table.SetPoint(2, 2.0) == ResultStatus::ok);
		VHAL_CHECK(table.SetPoint(3, 3.0) == ResultStatus::ok);

		VHAL_CHECK(table.Torque(0.0) == 0.0);
		VHAL_CHECK(table.Torque(0.25) == 1.0);
		VHAL_CHECK(table.Torque(0.5) == 2.0);
		VHAL_CHECK(table.Torque(0.75) == 3.0);

		// Between two points the value is linear: halfway between 0 and 1 is 0.5, and between 3 (at 3/4 turn) and 0 (at 1 turn) the
		// value at 7/8 turn is 3 + 0.5 (0 - 3) = 1.5.
		VHAL_CHECK(table.Torque(0.125) == 0.5);
		VHAL_CHECK(table.Torque(0.875) == 1.5);

		// The angle wraps at one turn: one turn more or less gives the same torque.
		VHAL_CHECK(table.Torque(1.125) == 0.5);
		VHAL_CHECK(table.Torque(-0.875) == 0.5);
	}

	// The refusing setter: an index out of range and a NaN value are invalidParameter, an infinite value is outOfRange, and the old
	// value stays.
	{
		Table4 table;
		VHAL_CHECK(table.SetPoint(1, 1.0) == ResultStatus::ok);
		VHAL_CHECK(table.SetPoint(4, 5.0) == ResultStatus::invalidParameter);
		VHAL_CHECK(table.SetPoint(1, std::numeric_limits<double>::quiet_NaN()) == ResultStatus::invalidParameter);
		VHAL_CHECK(table.SetPoint(1, std::numeric_limits<double>::infinity()) == ResultStatus::outOfRange);
		VHAL_CHECK(table.Torque(0.25) == 1.0);
	}

	// A non-finite angle (a failed encoder) gives zero torque, not a table entry chosen by an undefined conversion. Every point is 2,
	// so any entry the conversion could reach would show as 2. Learn refuses the angle as invalidParameter, and no cell changes.
	{
		Table4 table;
		VHAL_CHECK(table.SetPoint(0, 2.0) == ResultStatus::ok);
		VHAL_CHECK(table.SetPoint(1, 2.0) == ResultStatus::ok);
		VHAL_CHECK(table.SetPoint(2, 2.0) == ResultStatus::ok);
		VHAL_CHECK(table.SetPoint(3, 2.0) == ResultStatus::ok);

		VHAL_CHECK(table.Torque(std::numeric_limits<double>::quiet_NaN()) == 0.0);
		VHAL_CHECK(table.Torque(std::numeric_limits<double>::infinity()) == 0.0);
		VHAL_CHECK(table.Torque(-std::numeric_limits<double>::infinity()) == 0.0);

		Learn4 learner;
		VHAL_CHECK(learner.StartLearning() == ResultStatus::ok);
		VHAL_CHECK(learner.Learn(std::numeric_limits<double>::quiet_NaN(), 5.0) == ResultStatus::invalidParameter);
		VHAL_CHECK(learner.Learn(std::numeric_limits<double>::infinity(), 5.0) == ResultStatus::invalidParameter);
		VHAL_CHECK(learner.Torque(0.0) == 0.0);
		VHAL_CHECK(learner.Torque(0.5) == 0.0);
	}

	// Learning: a refused call before the learning starts and after it stops, the run speed, and the converged table.
	{
		Learn4 table;
		VHAL_CHECK(table.Learn(0.0, 5.0) == ResultStatus::notReady);
		VHAL_CHECK(table.RunSpeed() == 0.5);
		VHAL_CHECK(table.StartLearning() == ResultStatus::ok);

		// Each cell is visited 20 times with its target. The error of a cell after M visits is 0.5^M times its first error, and the
		// first error is at most 0.9 (the target minus the table's zero). So the error is at most 0.9 * 0.5^20, about 8.6e-7.
		constexpr int visits = 20;
		double targets[4] = {0.0, 0.0, 0.0, 0.0};

		for (int k = 0; k < 4; k++) {
			targets[k] = 0.7 + 0.2 * std::sin(Simulation::TwoPi<double>() * 3.0 * static_cast<double>(k) / 4.0);
		}

		for (int visit = 0; visit < visits; visit++) {
			for (int k = 0; k < 4; k++) {
				VHAL_CHECK(table.Learn(static_cast<double>(k) / 4.0, targets[k]) == ResultStatus::ok);
			}
		}

		// StopLearning removes the mean over the turn, which is 0.7 plus the mean of the errors. The error of a cell after the removal is
		// its own error minus the mean of the errors, so it is at most 2 * 0.9 * 0.5^20, about 1.72e-6. The bound is 2e-6.
		VHAL_CHECK(table.StopLearning() == ResultStatus::ok);
		for (int k = 0; k < 4; k++) {
			const double expected = targets[k] - 0.7;

			VHAL_CHECK(Near(table.Torque(static_cast<double>(k) / 4.0), expected, 2.0e-6));
		}

		// Learning has stopped: a new visit is refused.
		VHAL_CHECK(table.Learn(0.0, 5.0) == ResultStatus::notReady);
	}

	// The fraction of a turn is in [0, 1). A float slightly below zero rounds to exactly 1 when it is wrapped (-1e-9 + 1 is 1.0f), so the
	// wrap takes the guard that maps such a value to 0, and the result stays below one.
	VHAL_CHECK(Compensation::CoggingDetail::WrapTurn<float>(-1.0e-9f) < 1.0f);
	VHAL_CHECK(Compensation::CoggingDetail::WrapTurn<float>(-1.0e-9f) >= 0.0f);
	VHAL_CHECK(Compensation::CoggingDetail::WrapTurn<float>(2.25f) == 0.25f);

	return VhalCheck::Finish("TestCogging");
}
