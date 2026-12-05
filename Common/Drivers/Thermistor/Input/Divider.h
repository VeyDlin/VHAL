#pragma once
#include <Drivers/Thermistor/Result.h>
#include <concepts>


namespace Thermistor {


enum class Side : uint8 {
	low,
	high
};


[[noreturn]] inline void ThermistorDividerPullUpMustBePositive() {
	std::abort();
}


[[noreturn]] inline void ThermistorDividerSeriesMustNotBeNegative() {
	std::abort();
}


[[noreturn]] inline void ThermistorDividerBitsMustBeOneToSixteen() {
	std::abort();
}


// The resistive divider around one thermistor.
//
//   low side:  supply --- pull-up --- node --- thermistor + series --- ground
//   high side: supply --- thermistor + series --- node --- pull-up --- ground
//
// The node is the ADC input. The optional series resistor is in series with the thermistor, so the branch resistance is the
// thermistor plus the series resistor; the thermistor's resistance is the branch minus the series resistor. The code forms are
// ratiometric and need no reference voltage: a code is the fraction of full scale that the node reaches.
template<std::floating_point Type = float>
class Divider {
public:
	using ValueType = Type;


private:
	Type pullUp;
	Type series;
	Side thermistorSide;
	uint8 adcBits;


	// The branch resistance of a thermistor resistance, with the series resistor included. A zero thermistor is a short and an
	// infinite one is an open.
	constexpr Result<Type> BranchResistance(Type ohms) const {
		if (!(ohms == ohms)) {
			return Result<Type>(Fault::invalidInput);
		}
		if (IsInfinite(ohms)) {
			return Result<Type>(Fault::open);
		}
		if (ohms < Type(0)) {
			return Result<Type>(Fault::invalidInput);
		}
		if (ohms == Type(0)) {
			return Result<Type>(Fault::shorted);
		}

		const Type branch = ohms + series;
		if (IsInfinite(branch)) {
			return Result<Type>(Fault::open);
		}
		return Result<Type>(branch);
	}


	// The thermistor resistance of the fraction of the supply that the node reaches. Zero and one are the rails: low side is a
	// short at zero and an open at one, high side the other way round.
	constexpr Result<Type> FromFraction(Type fraction) const {
		const bool low = thermistorSide == Side::low;
		if (!(fraction > Type(0))) {
			return Result<Type>(low ? Fault::shorted : Fault::open);
		}
		if (!(fraction < Type(1))) {
			return Result<Type>(low ? Fault::open : Fault::shorted);
		}

		const Type branch = low
			? pullUp * fraction / (Type(1) - fraction)
			: pullUp * (Type(1) - fraction) / fraction;
		if (IsInfinite(branch)) {
			return Result<Type>(Fault::open);
		}
		const Type ohms = branch - series;

		// The division rounds, so a shorted thermistor behind a series resistor can come back as a few millionths of an ohm.
		// The margin is a millionth of the series resistor, which keeps a real thermistor of any useful value in range.
		const Type margin = series * Type(1e-6) + Type(1e-6);
		if (!(ohms > margin)) {
			return Result<Type>(Fault::shorted);
		}
		return Result<Type>(ohms);
	}


	// The fraction of full scale that the input ohms produce, with the series resistor included.
	constexpr Result<Type> ToFraction(Type ohms) const {
		const Result<Type> branchResult = BranchResistance(ohms);
		if (branchResult.IsErr()) {
			return Result<Type>(branchResult.Error());
		}

		const Type branch = branchResult.Value();
		const Type total = pullUp + branch;
		if (IsInfinite(total)) {
			return Result<Type>(Fault::open);
		}
		const Type fraction = thermistorSide == Side::low
			? branch / total
			: pullUp / total;
		return Result<Type>(fraction);
	}


	static constexpr uint32 FullScale(uint8 bits) {
		return (static_cast<uint32>(1) << bits) - 1;
	}


public:
	constexpr Divider(
		Type pullUpOhms,
		Side side,
		Type seriesOhms = Type(0),
		uint8 bits = 12) :
		pullUp(pullUpOhms),
		series(seriesOhms),
		thermistorSide(side),
		adcBits(bits) {
		if (!(pullUpOhms > Type(0)) || IsInfinite(pullUpOhms)) {
			ThermistorDividerPullUpMustBePositive();
		}
		if (!(seriesOhms >= Type(0)) || IsInfinite(seriesOhms)) {
			ThermistorDividerSeriesMustNotBeNegative();
		}
		if (bits < 1 || bits > 16) {
			ThermistorDividerBitsMustBeOneToSixteen();
		}
	}


	constexpr Type PullUp() const {
		return pullUp;
	}


	constexpr Type Series() const {
		return series;
	}


	constexpr Side ThermistorSide() const {
		return thermistorSide;
	}


	constexpr uint8 Bits() const {
		return adcBits;
	}


	// The thermistor resistance at a node voltage. A zero or negative supply is zeroReference, a voltage outside the supply rails
	// is outOfRange, and a node at a rail is open or shorted according to the side of the thermistor.
	constexpr Result<Type> FromVoltage(Type volts, Type supply) const {
		if (!(supply > Type(0)) || IsInfinite(supply)) {
			return Result<Type>(Fault::zeroReference);
		}
		if (!(volts == volts) || IsInfinite(volts)) {
			return Result<Type>(Fault::invalidInput);
		}
		if (volts < Type(0) || volts > supply) {
			return Result<Type>(Fault::outOfRange);
		}
		return FromFraction(volts / supply);
	}


	// The thermistor resistance at an ADC code. The conversion is ratiometric, so no reference voltage is needed.
	constexpr Result<Type> FromCode(uint16 code, uint8 bits) const {
		if (bits < 1 || bits > 16) {
			return Result<Type>(Fault::invalidInput);
		}

		const uint32 fullScale = FullScale(bits);
		if (static_cast<uint32>(code) > fullScale) {
			return Result<Type>(Fault::outOfRange);
		}
		return FromFraction(static_cast<Type>(code) / static_cast<Type>(fullScale));
	}


	// The thermistor resistance at an ADC code, with the divider's own bit count.
	constexpr Result<Type> FromCode(uint16 code) const {
		return FromCode(code, adcBits);
	}


	// The node voltage of a thermistor resistance. A zero or negative supply is zeroReference, a zero resistance is shorted and
	// an infinite one is open.
	constexpr Result<Type> ToVoltage(Type ohms, Type supply) const {
		if (!(supply > Type(0)) || IsInfinite(supply)) {
			return Result<Type>(Fault::zeroReference);
		}

		const Result<Type> fractionResult = ToFraction(ohms);
		if (fractionResult.IsErr()) {
			return Result<Type>(fractionResult.Error());
		}
		return Result<Type>(supply * fractionResult.Value());
	}


	// The ADC code of a thermistor resistance, rounded to the nearest code. A zero resistance is shorted and an infinite one is
	// open. The bit count must be between 1 and 16.
	constexpr Result<uint16> ToCode(Type ohms, uint8 bits) const {
		if (bits < 1 || bits > 16) {
			return Result<uint16>(Fault::invalidInput);
		}

		const Result<Type> fractionResult = ToFraction(ohms);
		if (fractionResult.IsErr()) {
			return Result<uint16>(fractionResult.Error());
		}

		const uint32 fullScale = FullScale(bits);
		const Type scaled = fractionResult.Value() * static_cast<Type>(fullScale) + Type(0.5);
		uint32 code = static_cast<uint32>(scaled);
		if (code > fullScale) {
			code = fullScale;
		}
		return Result<uint16>(static_cast<uint16>(code));
	}


	// The ADC code of a thermistor resistance, with the divider's own bit count.
	constexpr Result<uint16> ToCode(Type ohms) const {
		return ToCode(ohms, adcBits);
	}


	// The ADC code of a threshold, as a plain constant. This is the form an interrupt compares with: the curve's resistance and
	// the division are both evaluated at compile time, so no floating-point code reaches the run time. A curve error, an invalid
	// bit count or a short does not compile.
	constexpr uint16 ToCode(const Result<Type>& ohms, uint8 bits) const {
		return ToCode(ohms.Value(), bits).Value();
	}
};


}
