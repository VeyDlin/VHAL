#pragma once
#include <Utilities/Math/IQMath/IQ.h>
#include <concepts>
#include <cstddef>
#include <type_traits>


namespace Compensation {


// The configuration of an anti-cogging table. The number type appears here once: CoggingBuilder<float>() and so on. The builder
// accepts its calls in any order; the rules of the finished configuration are checked by Cogging. The table holds the torque at
// N equally spaced angles over one turn, in N m. The learning gain is a fraction per visit, and the run speed is in turns per second.
// The learning arguments are double constants: a float or double table converts them to its type, and an IQ table converts them from
// float, after the range check of Cogging.
//
//   using Cogging = Compensation::Cogging<+[] {
//       return Compensation::CoggingBuilder<float>().Points(64).Table().Learning(0.1f, 0.5f);
//   }>;
template<RealType T>
class CoggingBuilder {
public:
	using Real = T;


private:
	std::size_t pointsValue = 0;
	double gainValue = 0.0;
	double speedValue = 0.0;
	bool hasTable = false;
	bool hasLearning = false;


public:
	// The number of points over one turn.
	constexpr CoggingBuilder& Points(std::size_t count) {
		pointsValue = count;
		return *this;
	}


	// The table of points, set by SetPoint.
	constexpr CoggingBuilder& Table() {
		hasTable = true;
		return *this;
	}


	// The learning mode: the gain of one visit (0 < gain <= 1) and the speed of the learning run, turns per second.
	constexpr CoggingBuilder& Learning(double gain, double speed) {
		gainValue = gain;
		speedValue = speed;
		hasLearning = true;
		return *this;
	}


	constexpr std::size_t PointsValue() const {
		return pointsValue;
	}


	constexpr bool HasTable() const {
		return hasTable;
	}


	constexpr bool HasLearning() const {
		return hasLearning;
	}


	constexpr double GainValue() const {
		return gainValue;
	}


	constexpr double SpeedValue() const {
		return speedValue;
	}
};


template<typename Builder>
concept CoggingBuilderType = requires {
	typename Builder::Real;
} && RealType<typename Builder::Real> && std::same_as<Builder, CoggingBuilder<typename Builder::Real>>;


}
