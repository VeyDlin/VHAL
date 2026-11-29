#pragma once
#include <Utilities/CompileTime/Require.h>
#include <Utilities/Math/FOC/LoopBuilder.h>
#include <Utilities/Math/FOC/LoopState.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/NumberRange.h>
#include <Utilities/Result/ResultStatus.h>
#include <cmath>
#include <concepts>
#include <limits>


// Bus voltage compensation. The duties of the modulator are per unit of the nominal bus voltage: a duty 0.5 + v is the phase
// voltage v of the nominal bus. When the measured bus voltage is Vm, the same voltage is v nominal / Vm of the measured bus, so
// the centred duty is scaled by nominal / Vm after the modulator (the modulators are linear up to the clamp, so this is the same
// as scaling the command). The scale is computed when the measurement is set, so a tick has one multiply per duty.
// The nominal voltage is the build-time value (Bus), and SetBusVoltage gives the measured one. Without this module the command is
// per unit of the bus voltage that the modulator is given, and the loop does not compensate.
namespace FOC {


namespace Tag {


struct BusCompensation;


}


template<typename Self>
struct BusCompensationApi;


template<typename Self, typename T>
struct BusCompensationRuntime;


namespace Tag {


struct BusCompensation : ModuleTag<Role::bus, BusCompensation> {
	// The build-time values: the nominal bus voltage in volts.
	template<RealType T>
	struct Config {
		T nominal = T(0);
	};


	// The run-time values: the nominal voltage the setter divides by, and the scale nominal / measured the step multiplies by.
	template<RealType T, typename Chain>
	struct Data {
		T nominal = T(0);
		T scale = T(1);
	};


	template<typename Self>
	using Builder = BusCompensationApi<Self>;


	template<typename Self, typename T>
	using Runtime = BusCompensationRuntime<Self, T>;


	// A ratio that does not fit the number type: a float ratio that is infinite, or an IQ ratio at the saturated raw value.
	template<RealType T>
	static constexpr bool Saturated(T ratio) {
		if constexpr (IQType<T>) {
			return ratio.raw == std::numeric_limits<int32>::max() || ratio.raw == std::numeric_limits<int32>::min();
		} else {
			return !std::isfinite(ratio);
		}
	}


	template<typename Chain, typename Bus>
	static constexpr void Init(const Chain& chain, Bus& bus) {
		using T = typename Chain::ValueType;
		const Config<T>& config = chain;
		Data<T, Chain>& data = LoopAccess::template DataOf<BusCompensation>(bus);
		data.nominal = config.nominal;
	}


	// The duties are scaled about 0.5 by nominal / measured. The scale is read only; it changes in SetBusVoltage.
	template<typename Chain, typename Bus>
	static constexpr void Step(const Chain&, LoopState<typename Chain::ValueType>& state, Bus& bus) {
		using T = typename Chain::ValueType;
		const T scale = LoopAccess::template DataOf<BusCompensation>(bus).scale;
		for (T& duty : state.duty) {
			duty = T(0.5) + ((duty - T(0.5)) * scale);
		}
	}


	// The measured voltage back to the nominal one, so the scale is 1.
	template<typename Bus>
	static constexpr void Reset(Bus& bus) {
		using T = typename Bus::ValueType;
		LoopAccess::template DataOf<BusCompensation>(bus).scale = T(1);
	}
};


}


// The builder method of the bus compensation. The nominal voltage is positive and beyond the range of the number type.
template<typename Self>
struct BusCompensationApi {
	template<std::floating_point F>
	constexpr auto BusCompensation(F nominalVolts) const {
		using T = typename Self::ValueType;
		const Self& self = static_cast<const Self&>(*this);
		double magnitude = static_cast<double>(nominalVolts < F(0) ? -nominalVolts : nominalVolts);
		Require<"FOC: the bus voltage must be positive">(RealFrom<T>(nominalVolts) > T(0));
		Require<"FOC: the bus voltage is beyond the range of the number type">(magnitude <= NumberRange<T>::maxAbs);
		if constexpr (Self::template Has<Tag::BusCompensation>) {
			Require<"FOC: BusCompensation is given twice">(false);
			return self;
		} else {
			typename Tag::BusCompensation::template Config<T> value;
			value.nominal = RealFrom<T>(nominalVolts);
			return self.template Add<Tag::BusCompensation>(value);
		}
	}
};


// The run-time setter of the measured bus voltage. A value that is not positive or not finite is invalidParameter, and the
// previous scale is kept. A ratio nominal / measured that does not fit the number type is outOfRange, and it is also kept.
template<typename Self, typename T>
struct BusCompensationRuntime {
	ResultStatus SetBusVoltage(T volts) {
		if (!(volts > T(0)) || volts - volts != T(0)) {
			return ResultStatus::invalidParameter;
		}
		Self& self = static_cast<Self&>(*this);
		T nominal = LoopAccess::template DataOf<Tag::BusCompensation>(self).nominal;
		T ratio = nominal / volts;
		if (Tag::BusCompensation::Saturated<T>(ratio)) {
			return ResultStatus::outOfRange;
		}
		LoopAccess::template DataOf<Tag::BusCompensation>(self).scale = ratio;
		return ResultStatus::ok;
	}
};


}
