#pragma once
#include <Drivers/Thermistor/Result.h>
#include <Utilities/Math/ConstexprMath.h>
#include <concepts>


namespace Thermistor {


[[noreturn]] inline void ThermistorBetaResistanceMustBePositive() {
	std::abort();
}


[[noreturn]] inline void ThermistorBetaMustBePositive() {
	std::abort();
}


[[noreturn]] inline void ThermistorBetaRangeMustIncrease() {
	std::abort();
}


// A Beta curve: R = R25 exp(B (1/T - 1/T25)), with the temperatures in kelvin. The reference temperature defaults to 25 degC and
// may be stated by the datasheet instead. The curve has a temperature range, and a resistance or a temperature outside it is
// refused rather than extrapolated.
template<std::floating_point Type = float>
class Beta {
public:
	using ValueType = Type;


private:
	Type r25;
	Type betaKelvin;
	Type referenceCelsius;
	Type minCelsius;
	Type maxCelsius;


public:
	constexpr Beta(
		Type r25Ohms,
		Type beta,
		Type reference = Type(25),
		Type minimum = Type(-55),
		Type maximum = Type(150)) :
		r25(r25Ohms),
		betaKelvin(beta),
		referenceCelsius(reference),
		minCelsius(minimum),
		maxCelsius(maximum) {
		if (!(r25Ohms > Type(0)) || IsInfinite(r25Ohms)) {
			ThermistorBetaResistanceMustBePositive();
		}
		if (!(beta > Type(0)) || IsInfinite(beta)) {
			ThermistorBetaMustBePositive();
		}
		if (!(minimum < maximum) || !(reference > Type(-273.15))) {
			ThermistorBetaRangeMustIncrease();
		}
	}


	constexpr Type R25() const {
		return r25;
	}


	constexpr Type BetaKelvin() const {
		return betaKelvin;
	}


	constexpr Type ReferenceCelsius() const {
		return referenceCelsius;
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

		const Type referenceKelvin = referenceCelsius + Type(273.15);
		const Type kelvin = Type(1) / (Type(1) / referenceKelvin + ConstexprMath::Logarithm(ohms / r25) / betaKelvin);
		Type celsius = kelvin - Type(273.15);

		// The rounding of the logarithm and the exponential moves a value at an endpoint by a few ulps. A margin of a thousandth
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

		const Type referenceKelvin = referenceCelsius + Type(273.15);
		const Type kelvin = celsius + Type(273.15);
		const Type ohms = r25 * ConstexprMath::Exponential(betaKelvin * (Type(1) / kelvin - Type(1) / referenceKelvin));
		return Result<Type>(ohms);
	}
};


}
