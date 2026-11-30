#pragma once
#include <Utilities/Math/FOC/ClarkeTransformation.h>
#include <Utilities/Math/FOC/LoopBuilder.h>
#include <Utilities/Math/FOC/LoopState.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Result/ResultStatus.h>
#include <cmath>
#include <concepts>


// Phase current sensing with two shunts. The user gives the raw phase currents a and b of each tick (SetPhaseCurrents); each is
// corrected by its offset and gain, current = (raw - offset) gain, and the phase c is -a - b. The stationary currents are the
// amplitude-invariant Clarke transformation of the two phases: alpha = a, beta = (a + 2b) / sqrt3 (ClarkeTransformation.h; Krause,
// Wasynczuk, Sudhoff and Pekarek, Analysis of Electric Machinery and Drive Systems, 3rd ed.). They
// are kept in the module's data for a current loop; the loop's signals are not changed.
//
// The offsets and the gains are run-time values: the defaults are an offset of 0 and a gain of 1, and SetCurrentOffset and
// SetCurrentGain change them. A raw value that is NaN or infinite gives the zero vector for that tick (float and double).
namespace FOC {


namespace Tag {


struct CurrentSense;


}


template<typename Self>
struct CurrentSenseApi;


template<typename Self, typename T>
struct CurrentSenseRuntime;


namespace Tag {


struct CurrentSense : ModuleTag<Role::currents, CurrentSense> {
	// The run-time values: the raw phase currents of the tick, the offset and gain of each phase, and the stationary currents.
	template<RealType T, typename Chain>
	struct Data {
		T phaseA = T(0);
		T phaseB = T(0);
		T offsetA = T(0);
		T offsetB = T(0);
		T gainA = T(1);
		T gainB = T(1);
		T alpha = T(0);
		T beta = T(0);
	};


	template<typename Self>
	using Builder = CurrentSenseApi<Self>;


	template<typename Self, typename T>
	using Runtime = CurrentSenseRuntime<Self, T>;


	// The Clarke transformation of the corrected phase currents, amplitude invariant, in two-current form.
	template<typename Chain, typename Bus>
	static constexpr void Step(const Chain&, LoopState<typename Chain::ValueType>&, Bus& bus) {
		using T = typename Chain::ValueType;
		Data<T, Chain>& data = LoopAccess::template DataOf<CurrentSense>(bus);

		typename ClarkeTransformation<T>::Phase phase;
		if constexpr (IQType<T>) {
			// The corrected currents and the third phase are formed from the wide products and saturate once, at the end.
			int64 wideA = T::WideScaleExact(static_cast<int64>(data.phaseA.raw) - data.offsetA.raw, data.gainA);
			int64 wideB = T::WideScaleExact(static_cast<int64>(data.phaseB.raw) - data.offsetB.raw, data.gainB);
			phase.a = T::FromWide(wideA);
			phase.b = T::FromWide(wideB);
			phase.c = T::FromWide(-wideA - wideB);
		} else {
			phase.a = (data.phaseA - data.offsetA) * data.gainA;
			phase.b = (data.phaseB - data.offsetB) * data.gainB;
			phase.c = -phase.a - phase.b;
		}

		ClarkeTransformation<T> clarke;
		clarke.SetPhase(phase).Resolve(ClarkeTransformation<T>::CurrentsMode::C2);
		typename ClarkeTransformation<T>::Clarke stationary = clarke.GetClarke();
		data.alpha = stationary.alpha;
		data.beta = stationary.beta;
	}


	// The raw currents and the stationary currents back to zero. The offsets and the gains are calibration and are kept.
	template<typename Bus>
	static constexpr void Reset(Bus& bus) {
		using T = typename Bus::ValueType;
		Data<T, typename Bus::Config>& data = LoopAccess::template DataOf<CurrentSense>(bus);
		data.phaseA = T(0);
		data.phaseB = T(0);
		data.alpha = T(0);
		data.beta = T(0);
	}


	// A raw current that is NaN or infinite gives the zero vector for that tick (float and double; IQ has no such value).
	template<typename Bus>
	static constexpr bool Finite(Bus& bus) {
		using T = typename Bus::ValueType;
		if constexpr (IQType<T>) {
			return true;
		} else {
			const Data<T, typename Bus::Config>& data = LoopAccess::template DataOf<CurrentSense>(bus);
			return std::isfinite(data.phaseA) && std::isfinite(data.phaseB);
		}
	}
};


}


// The builder method of the current sensing.
template<typename Self>
struct CurrentSenseApi {
	constexpr auto CurrentSense() const {
		const Self& self = static_cast<const Self&>(*this);
		if constexpr (Self::template Has<Tag::CurrentSense>) {
			Require<"FOC: CurrentSense is given twice">(false);
			return self;
		} else {
			return self.template Add<Tag::CurrentSense>(typename Tag::CurrentSense::template Config<typename Self::ValueType>{});
		}
	}
};


// The raw phase currents of the tick, and the run-time offsets and gains. SetPhaseCurrents returns the loop, as the other setters
// of a tick; the offsets and gains refuse a value that is not finite, with invalidParameter, and keep the previous one.
template<typename Self, typename T>
struct CurrentSenseRuntime {
	Self& SetPhaseCurrents(T a, T b) {
		Self& self = static_cast<Self&>(*this);
		Tag::CurrentSense::Data<T, typename Self::Config>& data = LoopAccess::template DataOf<Tag::CurrentSense>(self);
		data.phaseA = a;
		data.phaseB = b;
		return self;
	}


	ResultStatus SetCurrentOffset(T a, T b) {
		if (!Finite(a) || !Finite(b)) {
			return ResultStatus::invalidParameter;
		}
		Self& self = static_cast<Self&>(*this);
		Tag::CurrentSense::Data<T, typename Self::Config>& data = LoopAccess::template DataOf<Tag::CurrentSense>(self);
		data.offsetA = a;
		data.offsetB = b;
		return ResultStatus::ok;
	}


	ResultStatus SetCurrentGain(T a, T b) {
		if (!Finite(a) || !Finite(b)) {
			return ResultStatus::invalidParameter;
		}
		Self& self = static_cast<Self&>(*this);
		Tag::CurrentSense::Data<T, typename Self::Config>& data = LoopAccess::template DataOf<Tag::CurrentSense>(self);
		data.gainA = a;
		data.gainB = b;
		return ResultStatus::ok;
	}


private:
	// The value is a number of the type, so it is finite unless it is NaN or infinite, which compare unequal to themselves.
	static bool Finite(T value) {
		return value - value == T(0);
	}
};


}
