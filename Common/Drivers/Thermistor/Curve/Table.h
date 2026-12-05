#pragma once
#include <Drivers/Thermistor/Curve/Point.h>
#include <Drivers/Thermistor/Result.h>
#include <Utilities/Math/ConstexprMath.h>
#include <concepts>
#include <cstddef>
#include <initializer_list>


namespace Thermistor {


[[noreturn]] inline void ThermistorTableNeedsAtLeastTwoPoints() {
	std::abort();
}


[[noreturn]] inline void ThermistorTableTemperaturesMustIncrease() {
	std::abort();
}


[[noreturn]] inline void ThermistorTableResistancesMustDecrease() {
	std::abort();
}


[[noreturn]] inline void ThermistorTableResistancesMustBePositive() {
	std::abort();
}


[[noreturn]] inline void ThermistorTablePointCountMismatch() {
	std::abort();
}


// A table of datasheet points, stored in flash as an inline constexpr constant. The constructor is consteval: a table that is not
// strictly increasing in temperature or not strictly decreasing and positive in resistance does not compile. The temperature of
// a resistance is interpolated linearly in ln R; the resistance of a temperature is the inverse interpolation.
template<std::floating_point Type, uint16 Size>
class Table {
public:
	using ValueType = Type;


private:
	Point<Type> points[Size];


public:
	consteval Table(std::initializer_list<Point<Type>> list) : points{} {
		if (list.size() != static_cast<std::size_t>(Size)) {
			ThermistorTablePointCountMismatch();
		}
		if (Size < 2) {
			ThermistorTableNeedsAtLeastTwoPoints();
		}

		uint16 index = 0;
		for (const Point<Type>& point : list) {
			points[index] = point;
			index++;
		}

		for (uint16 i = 0; i < Size; i++) {
			if (!(points[i].ohms > Type(0))) {
				ThermistorTableResistancesMustBePositive();
			}
			if (i > 0) {
				if (!(points[i].celsius > points[i - 1].celsius)) {
					ThermistorTableTemperaturesMustIncrease();
				}
				if (!(points[i].ohms < points[i - 1].ohms)) {
					ThermistorTableResistancesMustDecrease();
				}
			}
		}
	}


	constexpr Type MinCelsius() const {
		return points[0].celsius;
	}


	constexpr Type MaxCelsius() const {
		return points[Size - 1].celsius;
	}


	constexpr Type MaxOhms() const {
		return points[0].ohms;
	}


	constexpr Type MinOhms() const {
		return points[Size - 1].ohms;
	}


	// The temperature of a resistance. A resistance outside the table's range is outOfRange.
	constexpr Result<Type> Temperature(Type ohms) const {
		if (!(ohms > Type(0)) || IsInfinite(ohms)) {
			return Result<Type>(Fault::outOfRange);
		}
		if (ohms > points[0].ohms || ohms < points[Size - 1].ohms) {
			return Result<Type>(Fault::outOfRange);
		}
		if (ohms == points[0].ohms) {
			return Result<Type>(points[0].celsius);
		}
		if (ohms == points[Size - 1].ohms) {
			return Result<Type>(points[Size - 1].celsius);
		}

		uint16 low = 0;
		uint16 high = static_cast<uint16>(Size - 1);
		while (static_cast<uint16>(high - low) > 1) {
			const uint16 middle = static_cast<uint16>((low + high) / 2);
			if (points[middle].ohms >= ohms) {
				low = middle;
			} else {
				high = middle;
			}
		}

		const Type logOhms = ConstexprMath::Logarithm(ohms);
		const Type logLow = ConstexprMath::Logarithm(points[low].ohms);
		const Type logHigh = ConstexprMath::Logarithm(points[high].ohms);
		const Type fraction = (logOhms - logLow) / (logHigh - logLow);
		return Result<Type>(points[low].celsius + fraction * (points[high].celsius - points[low].celsius));
	}


	// The resistance of a temperature. A temperature outside the table's range is outOfRange.
	constexpr Result<Type> Resistance(Type celsius) const {
		if (!(celsius >= points[0].celsius) || !(celsius <= points[Size - 1].celsius)) {
			return Result<Type>(Fault::outOfRange);
		}
		if (celsius == points[0].celsius) {
			return Result<Type>(points[0].ohms);
		}
		if (celsius == points[Size - 1].celsius) {
			return Result<Type>(points[Size - 1].ohms);
		}

		uint16 low = 0;
		uint16 high = static_cast<uint16>(Size - 1);
		while (static_cast<uint16>(high - low) > 1) {
			const uint16 middle = static_cast<uint16>((low + high) / 2);
			if (points[middle].celsius <= celsius) {
				low = middle;
			} else {
				high = middle;
			}
		}

		const Type fraction = (celsius - points[low].celsius) / (points[high].celsius - points[low].celsius);
		const Type logLow = ConstexprMath::Logarithm(points[low].ohms);
		const Type logHigh = ConstexprMath::Logarithm(points[high].ohms);
		return Result<Type>(ConstexprMath::Exponential(logLow + fraction * (logHigh - logLow)));
	}
};


}
