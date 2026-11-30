#pragma once
#include <Utilities/CompileTime/Require.h>
#include <Utilities/Math/FOC/LoopBuilder.h>
#include <Utilities/Math/FOC/LoopState.h>
#include <Utilities/Math/FOC/MeasuredAngle.h>
#include <Utilities/Math/FOC/Modules/Field/FieldWeakening.h>
#include <Utilities/Math/FOC/Modules/Option/Decoupling.h>
#include <Utilities/Math/FOC/Modules/Sensing/CurrentSense.h>
#include <Utilities/Math/FOC/ParkRotation.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/IQMath/IQSqrt.h>
#include <Utilities/Math/PID/Controller.h>
#include <Utilities/Math/SquareRoot.h>
#include <cmath>
#include <concepts>
#include <numbers>
#include <type_traits>


// The current torque path: two PI controllers on the d and q currents of the dq frame. The currents are the stationary currents of
// CurrentSense, turned by the electrical angle with the Park transformation in turns: id = alpha cos theta + beta sin theta and
// iq = beta cos theta - alpha sin theta. The voltages are per unit of the bus, so the loop's voltage output is the PI output, with
// the optional decoupling (Decoupling) added, and then limited to the linear range of the modulator, a circle of radius 1/2 for
// SinePwm and 1/sqrt3 for SpaceVector (the d axis is limited first, then the q axis to the remaining radius). The modulator then
// turns (vd, vq) into duties with the same angle.
//
// The controllers are PID::Controller types, each configured in its own builder lambda with the number type of the loop. The two
// controller types are the parameters of the module: CurrentLoop<Id, Iq>() adds CurrentLoopOf<Id, Iq>, which derives from
// Tag::CurrentLoop, so a loop has at most one of them (a second call, with the same or other controllers, is "given twice").
namespace FOC {


// 1 / sqrt3 in the number type: std::numbers for a float or double, and the float value rounded to an IQ at compile time.
template<RealType T>
constexpr T InverseSqrt3() {
	if constexpr (IQType<T>) {
		return RealFrom<T>(std::numbers::inv_sqrt3_v<float>);
	} else {
		return std::numbers::inv_sqrt3_v<T>;
	}
}


namespace Tag {


struct Alignment;
struct LibraryTrig;
struct SpaceVector;


}


template<typename Self>
struct CurrentLoopApi;


template<typename Self, typename T, typename Module>
struct CurrentLoopRuntime;


// Defined in Alignment.h, which holds the alignment's state. Returns true when the procedure holds the references and the value is
// kept in its saved slot for the restore that ends the procedure; false when the value goes to the loop (no procedure, or it has ended).
template<typename Chain, typename Bus, typename T>
bool AlignmentSetReference(Bus& bus, T id, T iq);


// Defined in Handover.h, which holds the procedure's references. Saves the user's references and writes the loop the ones the procedure
// does not hold.
template<typename Chain, typename Bus, typename T>
void HandoverSetReference(Bus& bus, T id, T iq);


namespace Tag {


struct CurrentLoop : ModuleTag<Role::torque, CurrentLoop> {
	template<typename Self>
	using Builder = CurrentLoopApi<Self>;


	// The derived parameterized modules define the steps and the data: a loop holds one of them.
};


template<typename IdController, typename IqController>
struct CurrentLoopOf : CurrentLoop {
	// The angle memory of the decoupling: the previous electrical angle, present only with the Decoupling option. primed is false until a
	// tick has stored an angle (after build, Reset or Start), and the first tick then has no speed.
	template<RealType T, bool Coupled>
	struct PreviousAngle {
		T previous = T(0);
		bool primed = false;
	};


	template<RealType T>
	struct PreviousAngle<T, false> {
	};


	// The run-time values: the two controllers, the references and the angle memory.
	template<RealType T, typename Chain>
	struct Data : PreviousAngle<T, Chain::template Has<Decoupling>> {
		static_assert(std::is_same_v<typename IdController::Type, T> && std::is_same_v<typename IqController::Type, T>,
			"FOC: the current controllers have the number type of the loop");

		IdController idController;
		IqController iqController;
		T idReference = T(0);
		T iqReference = T(0);
	};


	template<typename Self, typename T>
	using Runtime = CurrentLoopRuntime<Self, T, CurrentLoopOf<IdController, IqController>>;


	// Park in turns, the two controllers, the decoupling terms, and the circle limit.
	template<typename Chain, typename Bus>
	static constexpr void Step(const Chain& chain, LoopState<typename Chain::ValueType>& state, Bus& bus) {
		using T = typename Chain::ValueType;
		constexpr bool libraryTrig = Chain::template Has<LibraryTrig>;
		constexpr bool coupled = Chain::template Has<Decoupling>;
		constexpr bool spaceVector = Chain::template Has<Tag::SpaceVector>;

		Data<T, Chain>& data = LoopAccess::template DataOf<CurrentLoopOf>(bus);
		const typename Tag::CurrentSense::template Data<T, Chain>& sense = LoopAccess::template DataOf<Tag::CurrentSense>(bus);

		T id = T(0);
		T iq = T(0);
		ForwardPark<T, libraryTrig>(sense.alpha, sense.beta, state.theta, id, iq);

		T idReference = data.idReference;
		T iqReference = data.iqReference;
		if constexpr (Chain::template Has<Tag::FieldWeakening>) {
			typename Chain::template Found<Tag::FieldWeakening>::template Data<T, Chain>& weakening =
				LoopAccess::template DataOf<typename Chain::template Found<Tag::FieldWeakening>>(bus);
			weakening.limited = FieldWeakeningApply<T>(weakening.bounds, idReference, iqReference);
		}
		data.idController.SetReference(idReference).SetFeedback(id).Resolve();
		data.iqController.SetReference(iqReference).SetFeedback(iq).Resolve();
		T vd = data.idController.Get();
		T vq = data.iqController.Get();

		if constexpr (coupled) {
			const typename Decoupling::template Config<T>& coupling = chain;
			T turns = T(0);
			if constexpr (Chain::template Has<Tag::Handover>) {
				T angle = MeasuredAngle<Chain>(state, bus);
				turns = data.primed ? WrapTurns<T>(angle - data.previous) : T(0);
				data.previous = angle;
			} else {
				turns = data.primed ? WrapTurns<T>(state.theta - data.previous) : T(0);
				data.previous = state.theta;
			}
			data.primed = true;
			if constexpr (IQType<T>) {
				// Each axis is one wide sum, saturated once. Every operand is a product with the speed first, so no intermediate leaves
				// its exact range. |turns| <= 1/2 gives |turns raw| <= 2^23.
				// The d operand: crossD * turns is at most 2^30 raw, and WideScaleExact multiplies it by iq (|iq raw| <= 2^31) exactly.
				// The q operand: X = crossQd * id is formed wide, at most 2^31 * 2^31 / 2^24 = 2^38 raw, and kept wide. X * turns is at most
				// 2^38 * 2^23 = 2^61 raw, so its one rounding to Q is exact to half an LSB. The flux term crossPsi * turns is at most 2^30 raw.
				// The three values are summed in int64, so the q voltage is saturated once; the error of the q operand is at most 1/2 + 1/4
				// + 1/2 = 1.25 LSB (the rounding of X, the rounding of X turns scaled by |turns| <= 1/2, and the rounding of the flux term).
				int64 wideD = static_cast<int64>(vd.raw) - T::WideScaleExact(coupling.crossD.WideMultiply(turns), iq);
				int64 crossQdId = coupling.crossQd.WideMultiply(id);
				int64 wideQ = static_cast<int64>(vq.raw)
					+ ((crossQdId * static_cast<int64>(turns.raw) + (int64(1) << (T::q - 1))) >> T::q)
					+ coupling.crossPsi.WideMultiply(turns);
				vd = T::FromWide(wideD);
				vq = T::FromWide(wideQ);
			} else {
				vd -= coupling.crossD * turns * iq;
				vq += turns * ((coupling.crossQd * id) + coupling.crossPsi);
			}
		}

		constexpr T limit = spaceVector ? InverseSqrt3<T>() : RealFrom<T>(0.5f);
		if (vd > limit) {
			vd = limit;
		}
		if (vd < -limit) {
			vd = -limit;
		}
		T radicand = (limit * limit) - (vd * vd);
		if (radicand < T(0)) {
			radicand = T(0);
		}
		T vqLimit = T(0);
		if constexpr (IQType<T>) {
			vqLimit = sqrt(radicand);
		} else {
			vqLimit = SquareRoot(radicand);
		}
		if (vq > vqLimit) {
			vq = vqLimit;
		}
		if (vq < -vqLimit) {
			vq = -vqLimit;
		}

		state.vd = vd;
		state.vq = vq;
	}


	// The controllers and the references back to zero, and the angle memory too.
	template<typename Bus>
	static constexpr void Reset(Bus& bus) {
		using T = typename Bus::ValueType;
		Data<T, typename Bus::Config>& data = LoopAccess::template DataOf<CurrentLoopOf>(bus);
		data.idController.Reset();
		data.iqController.Reset();
		data.idReference = T(0);
		data.iqReference = T(0);
		if constexpr (Bus::Config::template Has<Decoupling>) {
			data.previous = T(0);
			data.primed = false;
		}
	}


	// A stopped or non-finite tick does not step the loop, so the angle it last stored is dropped: the next finite tick has no speed.
	template<typename Bus>
	static constexpr void Halt(Bus& bus) {
		using T = typename Bus::ValueType;
		if constexpr (Bus::Config::template Has<Decoupling>) {
			Data<T, typename Bus::Config>& data = LoopAccess::template DataOf<CurrentLoopOf>(bus);
			data.primed = false;
		}
	}


	// Called when the loop starts after Stop: the first tick after it has no previous angle.
	template<typename Bus>
	static constexpr void Restart(Bus& bus) {
		using T = typename Bus::ValueType;
		if constexpr (Bus::Config::template Has<Decoupling>) {
			Data<T, typename Bus::Config>& data = LoopAccess::template DataOf<CurrentLoopOf>(bus);
			data.primed = false;
		}
	}


	// A NaN or infinite reference gives the zero vector for the tick (float and double; IQ has no such value).
	template<typename Bus>
	static constexpr bool Finite(Bus& bus) {
		using T = typename Bus::ValueType;
		if constexpr (IQType<T>) {
			return true;
		} else {
			const Data<T, typename Bus::Config>& data = LoopAccess::template DataOf<CurrentLoopOf>(bus);
			return std::isfinite(data.idReference) && std::isfinite(data.iqReference);
		}
	}


	template<typename Chain>
	static constexpr void Validate(const Chain&) {
		Require<"FOC: CurrentLoop needs CurrentSense">(Chain::template Has<Tag::CurrentSense>);
	}
};


}


// The builder method of the current loop. The controllers are given as types; each is a PID::Controller of the loop's number type.
template<typename Self>
struct CurrentLoopApi {
	template<typename IdController, typename IqController>
	constexpr auto CurrentLoop() const {
		const Self& self = static_cast<const Self&>(*this);
		if constexpr (Self::template Has<Tag::CurrentLoop>) {
			Require<"FOC: CurrentLoop is given twice">(false);
			return self;
		} else {
			Require<"FOC: the current controllers have the number type of the loop">(
				std::is_same_v<typename IdController::Type, typename Self::ValueType>
				&& std::is_same_v<typename IqController::Type, typename Self::ValueType>);
			using Module = Tag::CurrentLoopOf<IdController, IqController>;
			return self.template Add<Module>(typename Module::template Config<typename Self::ValueType>{});
		}
	}
};


// The run-time setter of the current references, per unit of the bus in the dq frame (id, iq in amperes). The references are the
// set points of the controllers: a NaN or infinite value gives the zero vector for the tick.
template<typename Self, typename T, typename Module>
struct CurrentLoopRuntime {
	Self& SetCurrentReference(T id, T iq) {
		Self& self = static_cast<Self&>(*this);
		if constexpr (Self::Config::template Has<Tag::Handover>) {
			HandoverSetReference<typename Self::Config>(self, id, iq);
			return self;
		}
		if constexpr (Self::Config::template Has<Tag::Alignment>) {
			if (AlignmentSetReference<typename Self::Config>(self, id, iq)) {
				return self;
			}
		}
		typename Module::template Data<T, typename Self::Config>& data = LoopAccess::template DataOf<Module>(self);
		data.idReference = id;
		data.iqReference = iq;
		return self;
	}
};


}
