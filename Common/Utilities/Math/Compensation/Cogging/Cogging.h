#pragma once
#include <Utilities/Math/Compensation/Cogging/Builder.h>
#include <Utilities/Math/Finite.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/NumberRange.h>
#include <Utilities/Math/Setters.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cmath>
#include <cstddef>
#include <type_traits>


namespace Compensation {


namespace CoggingDetail {


// The fraction of an angle in turns: the angle wrapped to [0, 1). An IQ angle is wrapped on its raw value, which keeps the low Q bits.
template<typename Type>
constexpr Type WrapTurn(Type angleTurns) {
	if constexpr (IQType<Type>) {
		return Type::FromRaw(angleTurns.raw & (Type::one - 1));
	} else {
		// A result that rounds up to one is zero, as FOC::Tag::AbsoluteSensor::Fraction does: the float path never returns one.
		const Type fraction = angleTurns - std::floor(angleTurns);

		return fraction >= Type(1) ? Type(0) : fraction;
	}
}


// The whole part of a non-negative value, as an index. An IQ value is cut at its integer bits, which is the floor for a value >= 0.
template<typename Type>
constexpr std::size_t WholePart(Type value) {
	if constexpr (IQType<Type>) {
		return static_cast<std::size_t>(value.ToInt());
	} else {
		return static_cast<std::size_t>(value);
	}
}


// True when the value is not a number. An IQ value is never one.
template<typename F>
constexpr bool IsNotANumber(F value) {
	if constexpr (std::floating_point<F>) {
		return std::isnan(value);
	} else {
		return false;
	}
}


// True when the difference of two values fits the number type, so that a + (b - a) style update does not leave the range. An IQ
// difference is taken on the raw values in 64 bits. A floating-point difference is checked for finiteness.
template<typename Type>
constexpr bool DifferenceFits(Type a, Type b) {
	if constexpr (IQType<Type>) {
		const int64 difference = static_cast<int64>(a.raw) - static_cast<int64>(b.raw);

		return difference >= IQDetail::minRaw && difference <= IQDetail::maxRaw;
	} else {
		const Type difference = a - b;

		return IsFinite(difference);
	}
}


}


// The anti-cogging compensation: a table of the torque over one turn of the shaft, read by linear interpolation. The table has N
// points, entry k being the torque at the angle k / N turns, and the angle wraps at one turn. A cogging torque is periodic in the
// mechanical angle, so one turn holds the whole profile. The table is the torque the controller feeds forward, N m.
//
// The learning mode fills the table while the shaft runs at a constant speed. Each visit of the cell nearest to the angle moves the
// cell toward the measured torque by the gain: table[k] += gain (measured - table[k]). The measured torque is the torque that holds the
// speed, minus the known loads: it is the cogging profile plus a constant. StopLearning removes the mean over the turn, so the table
// holds the periodic part only. The table has no per-cell count, so the RAM is the table alone.
//
// The number type is float, double or IQ<Q>. An IQ table holds torques up to 2^(31 - Q) N m; the refusals of a value that does not fit
// (SetPoint, Learn, StopLearning) keep the table, and the interpolation is a convex combination of two entries, so it stays in range.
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
	static_assert(static_cast<double>(points) < NumberRange<Real>::maxAbs, "Cogging: Points must fit the number type");
	static_assert(!hasLearning || (config.GainValue() > 0.0 && config.GainValue() <= 1.0),
		"Cogging: the learning gain must be in (0, 1]");
	static_assert(!hasLearning || config.SpeedValue() > 0.0, "Cogging: the learning run speed must be positive");
	static_assert(!hasLearning || Setters::ValueFits<Real>(config.SpeedValue()),
		"Cogging: the learning run speed does not fit the number type");

	// The builder's constants are doubles; an IQ takes a float (RealFrom), so the constants are read as a float for IQ and as a double
	// otherwise. A float or double number type gets the same value as a cast of the double.
	using ConfigFloat = std::conditional_t<IQType<Real>, float, double>;

	static constexpr Real learningGain = hasLearning ? RealFrom<Real>(static_cast<ConfigFloat>(config.GainValue())) : Real{};
	static constexpr Real learningSpeed = hasLearning ? RealFrom<Real>(static_cast<ConfigFloat>(config.SpeedValue())) : Real{};
	static constexpr Real halfCell = RealFrom<Real>(static_cast<ConfigFloat>(0.5));

	std::array<Real, points> table{};
	[[no_unique_address]] std::conditional_t<hasLearning, LearningState, Empty> learning{};


public:
	constexpr Cogging() = default;


	// The torque, N m, to feed forward at an angle in turns. The angle wraps at one turn, and the value is linear between the two
	// points around it. A NaN or infinite angle gives zero torque.
	Real Torque(Real angleTurns) const {
		if (!Setters::ValueFits<Real>(angleTurns)) {
			return Real{};
		}

		const Real turn = CoggingDetail::WrapTurn<Real>(angleTurns);
		const Real position = turn * static_cast<Real>(points);
		std::size_t index = CoggingDetail::WholePart<Real>(position);

		if (index >= points) {
			index = points - 1;
		}

		const Real fraction = position - static_cast<Real>(index);
		const std::size_t next = (index + 1 == points) ? 0 : index + 1;

		return table[index] * (static_cast<Real>(1) - fraction) + table[next] * fraction;
	}


	// Sets the point k (torque at k / N turns), N m. An index of N or more is invalidParameter, a NaN is invalidParameter, and a value
	// that does not fit the number type (an infinite value included) is outOfRange; the old value stays.
	template<typename F>
	requires Setters::SetterValue<F, Real>
	ResultStatus SetPoint(std::size_t index, F value) {
		if (index >= points) {
			return ResultStatus::invalidParameter;
		}

		if (CoggingDetail::IsNotANumber(value)) {
			return ResultStatus::invalidParameter;
		}

		if (!Setters::ValueFits<Real>(value)) {
			return ResultStatus::outOfRange;
		}

		table[index] = Setters::ToNumber<Real>(value);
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
	// running; a NaN measurement is invalidParameter; a value that does not fit the number type, or a difference from the cell that does
	// not fit, is outOfRange and the cell keeps its value. A NaN or infinite angle is invalidParameter.
	ResultStatus Learn(Real angleTurns, Real measuredTorque) requires hasLearning {
		if (!learning.active) {
			return ResultStatus::notReady;
		}

		if (CoggingDetail::IsNotANumber(measuredTorque) || !Setters::ValueFits<Real>(angleTurns)) {
			return ResultStatus::invalidParameter;
		}

		const Real turn = CoggingDetail::WrapTurn<Real>(angleTurns);
		const Real position = turn * static_cast<Real>(points) + halfCell;
		const std::size_t cell = CoggingDetail::WholePart<Real>(position) % points;

		if (!Setters::ValueFits<Real>(measuredTorque) || !CoggingDetail::DifferenceFits<Real>(measuredTorque, table[cell])) {
			return ResultStatus::outOfRange;
		}

		table[cell] += learningGain * (measuredTorque - table[cell]);
		return ResultStatus::ok;
	}


	// Stops the learning and removes the mean of the table over the turn. Refused (notReady) when the learning is not running. When an
	// entry minus the mean does not fit the number type, the result is outOfRange, the table keeps its values, and the learning goes on.
	ResultStatus StopLearning() requires hasLearning {
		if (!learning.active) {
			return ResultStatus::notReady;
		}

		const Real mean = Mean();

		for (const Real value : table) {
			if (!CoggingDetail::DifferenceFits<Real>(value, mean)) {
				return ResultStatus::outOfRange;
			}
		}

		// The entries are rewritten one by one, so a tick between two writes reads a partly shifted table: the caller runs this in the
		// tick's context or holds the tick, as the page's Context section says.
		for (Real& value : table) {
			value -= mean;
		}

		learning.active = false;
		return ResultStatus::ok;
	}


private:
	// The mean of the table over the turn. An IQ sum is taken on the raw values in 64 bits, so it cannot overflow; the mean of values in
	// range is in range. A float sum may overflow to infinity, and StopLearning refuses that.
	Real Mean() const {
		if constexpr (IQType<Real>) {
			int64 sum = 0;

			for (const Real value : table) {
				sum += value.raw;
			}

			return Real::FromRaw(static_cast<int32>(sum / static_cast<int64>(points)));
		} else {
			Real sum = 0;

			for (const Real value : table) {
				sum += value;
			}

			return sum / static_cast<Real>(points);
		}
	}
};


}
