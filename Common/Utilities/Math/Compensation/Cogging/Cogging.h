#pragma once
#include <Utilities/Math/Compensation/Cogging/Builder.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cmath>
#include <cstddef>
#include <type_traits>


namespace Compensation {


// The anti-cogging compensation: a table of the torque over one turn of the shaft, read by linear interpolation. The table has N
// points, entry k being the torque at the angle k / N turns, and the angle wraps at one turn. A cogging torque is periodic in the
// mechanical angle, so one turn holds the whole profile. The table is the torque the controller feeds forward, N m.
//
// The learning mode fills the table while the shaft runs at a constant speed. Each visit of the cell nearest to the angle moves the
// cell toward the measured torque by the gain: table[k] += gain (measured - table[k]). The measured torque is the torque that holds the
// speed, minus the known loads: it is the cogging profile plus a constant. StopLearning removes the mean over the turn, so the table
// holds the periodic part only. The table has no per-cell count, so the RAM is the table alone.
//
// The configuration is a captureless lambda that returns a CoggingBuilder (see Builder.h). The rules of the configuration are checked
// here, on the finished builder, so each message names this class.
template<auto Make>
requires CoggingBuilderType<decltype(Make())>
class Cogging {
public:
	using Real = typename decltype(Make())::Real;


private:
	struct Empty {
	};


	struct LearningState {
		bool active = false;
	};


	static constexpr decltype(Make()) config = Make();
	static constexpr bool hasTable = config.HasTable();
	static constexpr bool hasLearning = config.HasLearning();
	static constexpr std::size_t points = config.PointsValue();

	static_assert(hasTable, "Cogging: give a Table");
	static_assert(points >= 3, "Cogging: Points must be at least 3");
	static_assert(!hasLearning || (Real(0) < config.GainValue() && config.GainValue() <= Real(1)),
		"Cogging: the learning gain must be in (0, 1]");
	static_assert(!hasLearning || Real(0) < config.SpeedValue(), "Cogging: the learning run speed must be positive");

	static constexpr Real learningGain = hasLearning ? config.GainValue() : static_cast<Real>(0);
	static constexpr Real learningSpeed = hasLearning ? config.SpeedValue() : static_cast<Real>(0);

	std::array<Real, points> table{};
	[[no_unique_address]] std::conditional_t<hasLearning, LearningState, Empty> learning{};


public:
	constexpr Cogging() = default;


	// The torque, N m, to feed forward at an angle in turns. The angle wraps at one turn, and the value is linear between the two
	// points around it.
	Real Torque(Real angleTurns) const {
		const Real turn = angleTurns - std::floor(angleTurns);
		const Real position = turn * static_cast<Real>(points);
		std::size_t index = static_cast<std::size_t>(position);

		if (index >= points) {
			index = points - 1;
		}

		const Real fraction = position - static_cast<Real>(index);
		const std::size_t next = (index + 1 == points) ? 0 : index + 1;

		return table[index] + fraction * (table[next] - table[index]);
	}


	// Sets the point k (torque at k / N turns), N m. An index of N or more is invalidParameter, a NaN is invalidParameter, and an
	// infinite value is outOfRange; the old value stays.
	ResultStatus SetPoint(std::size_t index, Real value) {
		if (index >= points) {
			return ResultStatus::invalidParameter;
		}

		if (std::isnan(value)) {
			return ResultStatus::invalidParameter;
		}

		if (std::isinf(value)) {
			return ResultStatus::outOfRange;
		}

		table[index] = value;
		return ResultStatus::ok;
	}


	// The run speed of the learning, turns per second.
	constexpr Real RunSpeed() const requires hasLearning {
		return learningSpeed;
	}


	// Starts the learning mode. The table keeps its values, and each visit moves its cell toward the measured torque.
	ResultStatus StartLearning() requires hasLearning {
		learning.active = true;
		return ResultStatus::ok;
	}


	// One visit of the learning run: the angle in turns and the measured torque, N m. Refused (notReady) when the learning is not
	// running; a NaN measurement is invalidParameter and an infinite one is outOfRange.
	ResultStatus Learn(Real angleTurns, Real measuredTorque) requires hasLearning {
		if (!learning.active) {
			return ResultStatus::notReady;
		}

		if (std::isnan(measuredTorque)) {
			return ResultStatus::invalidParameter;
		}

		if (std::isinf(measuredTorque)) {
			return ResultStatus::outOfRange;
		}

		const Real turn = angleTurns - std::floor(angleTurns);
		const std::size_t cell = static_cast<std::size_t>(std::floor(turn * static_cast<Real>(points) + static_cast<Real>(0.5))) % points;

		table[cell] += learningGain * (measuredTorque - table[cell]);
		return ResultStatus::ok;
	}


	// Stops the learning and removes the mean of the table over the turn. Refused (notReady) when the learning is not running.
	ResultStatus StopLearning() requires hasLearning {
		if (!learning.active) {
			return ResultStatus::notReady;
		}

		Real sum = 0;

		for (const Real value : table) {
			sum += value;
		}

		const Real mean = sum / static_cast<Real>(points);

		for (Real& value : table) {
			value -= mean;
		}

		learning.active = false;
		return ResultStatus::ok;
	}
};


}
