#pragma once
#include <Drivers/Thermistor/Curve/Point.h>
#include <Drivers/Thermistor/Result.h>
#include <Utilities/Math/ConstexprMath.h>
#include <concepts>


namespace Thermistor {


[[noreturn]] inline void ThermistorSteinhartHartPointsMustBeValid() {
	std::abort();
}


[[noreturn]] inline void ThermistorSteinhartHartPointsMustBeDistinct() {
	std::abort();
}


[[noreturn]] inline void ThermistorSteinhartHartPointsMustNotBeCollinear() {
	std::abort();
}


[[noreturn]] inline void ThermistorSteinhartHartRangeMustIncrease() {
	std::abort();
}


[[noreturn]] inline void ThermistorSteinhartHartCoefficientsMustNotBeFlat() {
	std::abort();
}


// The Steinhart-Hart equation 1/T = A + B ln R + C (ln R)^3, with the temperature in kelvin. The inverse, the resistance of a
// temperature, is the real root of the cubic in ln R, from Cardano's closed form. A curve outside its temperature range is refused.
template<std::floating_point Type = float>
class SteinhartHart {
public:
	using ValueType = Type;


private:
	Type a;
	Type b;
	Type c;
	Type minCelsius;
	Type maxCelsius;


	static constexpr Type Abs(Type value) {
		return value < Type(0) ? -value : value;
	}


public:
	constexpr SteinhartHart(Type coefficientA, Type coefficientB, Type coefficientC, Type minimum, Type maximum) :
		a(coefficientA),
		b(coefficientB),
		c(coefficientC),
		minCelsius(minimum),
		maxCelsius(maximum) {
		if (!(minimum < maximum) || !(minimum > Type(-273.15))) {
			ThermistorSteinhartHartRangeMustIncrease();
		}
		if (b == Type(0) && c == Type(0)) {
			ThermistorSteinhartHartCoefficientsMustNotBeFlat();
		}
	}


	// The three datasheet points define the coefficients. A point at or below absolute zero, a non-positive resistance, two
	// equal temperatures or three collinear points do not define a curve and do not compile.
	static consteval SteinhartHart FromPoints(
		Point<Type> first,
		Point<Type> second,
		Point<Type> third,
		Type minimum,
		Type maximum) {
		if (!(first.ohms > Type(0)) || !(second.ohms > Type(0)) || !(third.ohms > Type(0))
			|| !(first.celsius > Type(-273.15)) || !(second.celsius > Type(-273.15)) || !(third.celsius > Type(-273.15))) {
			ThermistorSteinhartHartPointsMustBeValid();
		}
		if (first.celsius == second.celsius || first.celsius == third.celsius || second.celsius == third.celsius) {
			ThermistorSteinhartHartPointsMustBeDistinct();
		}

		const Type x1 = ConstexprMath::Logarithm(first.ohms);
		const Type x2 = ConstexprMath::Logarithm(second.ohms);
		const Type x3 = ConstexprMath::Logarithm(third.ohms);
		const Type y1 = Type(1) / (first.celsius + Type(273.15));
		const Type y2 = Type(1) / (second.celsius + Type(273.15));
		const Type y3 = Type(1) / (third.celsius + Type(273.15));

		const Type x2Squared = x2 * x2;
		const Type x3Squared = x3 * x3;
		const Type x1Squared = x1 * x1;
		const Type determinant = (x2 - x1) * (x3Squared * x3 - x1Squared * x1)
			- (x3 - x1) * (x2Squared * x2 - x1Squared * x1);
		if (determinant == Type(0)) {
			ThermistorSteinhartHartPointsMustNotBeCollinear();
		}

		const Type coefficientB = ((y2 - y1) * (x3Squared * x3 - x1Squared * x1)
			- (y3 - y1) * (x2Squared * x2 - x1Squared * x1)) / determinant;
		const Type coefficientC = ((x2 - x1) * (y3 - y1) - (x3 - x1) * (y2 - y1)) / determinant;
		const Type coefficientA = y1 - coefficientB * x1 - coefficientC * x1Squared * x1;
		return SteinhartHart(coefficientA, coefficientB, coefficientC, minimum, maximum);
	}


	constexpr Type CoefficientA() const {
		return a;
	}


	constexpr Type CoefficientB() const {
		return b;
	}


	constexpr Type CoefficientC() const {
		return c;
	}


	constexpr Type MinCelsius() const {
		return minCelsius;
	}


	constexpr Type MaxCelsius() const {
		return maxCelsius;
	}


	constexpr Type MaxOhms() const {
		return Resistance(minCelsius).Value();
	}


	constexpr Type MinOhms() const {
		return Resistance(maxCelsius).Value();
	}


	// The temperature of a resistance. A resistance outside the curve's range is outOfRange.
	constexpr Result<Type> Temperature(Type ohms) const {
		if (!(ohms > Type(0)) || IsInfinite(ohms)) {
			return Result<Type>(Fault::outOfRange);
		}

		const Type logOhms = ConstexprMath::Logarithm(ohms);
		const Type inverseKelvin = a + b * logOhms + c * logOhms * logOhms * logOhms;
		if (!(inverseKelvin > Type(0))) {
			return Result<Type>(Fault::outOfRange);
		}

		Type celsius = Type(1) / inverseKelvin - Type(273.15);

		// The rounding of the logarithm and the closed form moves a value at an endpoint by a few ulps. A margin of a thousandth
		// of a degree keeps the endpoint inside the range; a value farther out is refused.
		constexpr Type margin = Type(1e-3);
		if (!(celsius >= minCelsius - margin) || !(celsius <= maxCelsius + margin)) {
			return Result<Type>(Fault::outOfRange);
		}
		if (celsius < minCelsius) {
			celsius = minCelsius;
		}
		if (celsius > maxCelsius) {
			celsius = maxCelsius;
		}
		return Result<Type>(celsius);
	}


	// The resistance of a temperature. A temperature outside the curve's range is outOfRange.
	constexpr Result<Type> Resistance(Type celsius) const {
		if (!(celsius >= minCelsius) || !(celsius <= maxCelsius)) {
			return Result<Type>(Fault::outOfRange);
		}

		const Type inverseKelvin = Type(1) / (celsius + Type(273.15));
		const Type logOhms = SolveLogResistance(inverseKelvin);
		return Result<Type>(ConstexprMath::Exponential(logOhms));
	}


private:
	// The real root of C x^3 + B x + (A - 1/T) = 0. For C = 0 the equation is linear. With a positive discriminant the root is
	// Cardano's sum of two cube roots. With a negative discriminant the three roots are real, and the curve's root is the middle
	// one, between the turning points.
	constexpr Type SolveLogResistance(Type inverseKelvin) const {
		if (c == Type(0)) {
			return (inverseKelvin - a) / b;
		}

		const Type p = b / c;
		const Type q = (a - inverseKelvin) / c;
		const Type halfQ = q / Type(2);
		const Type thirdP = p / Type(3);
		const Type discriminant = halfQ * halfQ + thirdP * thirdP * thirdP;

		if (discriminant >= Type(0)) {
			const Type root = ConstexprMath::SquareRoot(discriminant);
			return ConstexprMath::CubeRoot(-halfQ + root) + ConstexprMath::CubeRoot(-halfQ - root);
		}

		const Type radius = Type(2) * ConstexprMath::SquareRoot(-thirdP);
		Type cosine = (Type(3) * q) / (Type(2) * p) * ConstexprMath::SquareRoot(-Type(3) / p);
		if (cosine > Type(1)) {
			cosine = Type(1);
		}
		if (cosine < Type(-1)) {
			cosine = Type(-1);
		}

		const Type pi = static_cast<Type>(3.1415926535897932384626433832795029L);
		const Type twoPi = Type(2) * pi;
		const Type angle = ConstexprMath::Arctangent2(
			ConstexprMath::SquareRoot(Type(1) - cosine * cosine),
			cosine);

		const Type first = radius * ConstexprMath::Cosine(angle / Type(3));
		const Type second = radius * ConstexprMath::Cosine((angle - twoPi) / Type(3));
		const Type third = radius * ConstexprMath::Cosine((angle + twoPi) / Type(3));

		// A negative cubic coefficient makes the curve rise between two turning points and fall outside them. The three real roots
		// are one on each falling branch and one between the turning points; the thermistor's root is the middle one, whose
		// magnitude is below sqrt(-B / (3C)). The forward error picks between roots if rounding puts one on the boundary.
		const Type turn = b > Type(0) ? ConstexprMath::SquareRoot(-b / (Type(3) * c)) : Type(0);
		const Type firstError = Abs(a + b * first + c * first * first * first - inverseKelvin);
		const Type secondError = Abs(a + b * second + c * second * second * second - inverseKelvin);
		const Type thirdError = Abs(a + b * third + c * third * third * third - inverseKelvin);

		const bool firstInside = Abs(first) <= turn;
		const bool secondInside = Abs(second) <= turn;
		const bool thirdInside = Abs(third) <= turn;

		if (firstInside && (!secondInside || firstError <= secondError) && (!thirdInside || firstError <= thirdError)) {
			return first;
		}
		if (secondInside && (!thirdInside || secondError <= thirdError)) {
			return second;
		}
		if (thirdInside) {
			return third;
		}

		if (firstError <= secondError && firstError <= thirdError) {
			return first;
		}
		if (secondError <= thirdError) {
			return second;
		}
		return third;
	}
};


}
