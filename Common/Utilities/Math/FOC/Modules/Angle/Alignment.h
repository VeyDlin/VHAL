#pragma once
#include <Utilities/Math/FOC/LoopBuilder.h>
#include <Utilities/Math/FOC/LoopState.h>
#include <Utilities/Math/FOC/Modules/Angle/AbsoluteSensor.h>
#include <Utilities/Math/FOC/Modules/Angle/ResolverAngle.h>
#include <Utilities/Math/FOC/Modules/Torque/CurrentLoop.h>
#include <Utilities/Math/FOC/Modules/Torque/VoltageMode.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/NumberRange.h>
#include <concepts>


// Rotor alignment. For a configured number of ticks the voltage vector is held at electrical angle zero, and on the last of those
// ticks the zero offset of the absolute angle source is set to the mechanical angle the shaft has then. The rotor settles with its
// electrical angle at zero, so the zero offset is the mechanical angle at rest.
//
// The vector is the command of the voltage path, which puts the vector a quarter turn ahead of the electrical angle for a positive
// command. The alignment holds the electrical angle at 0.75 turn, so that the vector lies at 1 turn, which is zero. The alignment runs
// in the sensing role, after the angle source and before the voltage path, and the voltage path then keeps the command as its q-axis
// voltage. A negative command places the vector at 0.5 turn.
//
// With CurrentLoop the procedure holds an id reference instead of a voltage vector: the d current is the configured current, the q
// current is zero, and the electrical angle is held at zero, so the stator current lies on the d axis at zero. The alignment then
// needs the current, given with the ticks; the rotor settles with the same electrical angle as with the voltage vector.
//
// The procedure needs an absolute angle source (AbsoluteSensor or ResolverAngle) and a torque path (VoltageMode or CurrentLoop). It
// runs once after the loop is built; StartAlignment runs it again, and Reset makes the next run start from its first tick. After the
// last tick the loop runs as usual.
namespace FOC {


namespace Tag {


struct Alignment;


}


// The builder method of the procedure.
template<typename Self>
struct AlignmentApi;


// The run-time methods: StartAlignment and IsAligned.
template<typename Self, typename T>
struct AlignmentRuntime;


namespace Tag {


struct Alignment : ModuleTag<Role::sensing, Alignment> {
	// The build-time values: the number of ticks the vector is held.
	template<RealType T>
	struct Config {
		uint32 ticks = 1;
		T idCurrent = T(0);
		bool hasCurrent = false;
	};


	// The run-time values: the ticks of the procedure, and the ticks still to run (zero once the procedure is done).
	// The references of the current loop that the procedure replaces: with CurrentLoop, the values held before the procedure's first
	// tick, restored when it ends. Without CurrentLoop there are none, so a voltage loop carries no field for them.
	template<RealType T, bool Current>
	struct HeldReferences {
	};


	template<RealType T>
	struct HeldReferences<T, true> {
		T idReference = T(0);
		T iqReference = T(0);
		bool pending = false;
	};


	template<RealType T, typename Chain>
	struct Data : HeldReferences<T, Chain::template Has<CurrentLoop>> {
		uint32 ticks = 1;
		uint32 remaining = 1;
	};


	template<typename Self>
	using Builder = AlignmentApi<Self>;


	template<typename Self, typename T>
	using Runtime = AlignmentRuntime<Self, T>;


	template<typename Chain>
	static constexpr void Validate(const Chain& chain) {
		const Config<typename Chain::ValueType>& config = chain;
		Require<"FOC: Alignment needs an absolute angle source">(Chain::template Has<AbsoluteSensor> || Chain::template Has<ResolverAngle>);
		Require<"FOC: Alignment needs VoltageMode or CurrentLoop">(Chain::template Has<VoltageMode> || Chain::template Has<CurrentLoop>);
		Require<"FOC: Alignment current needs CurrentLoop">(!config.hasCurrent || Chain::template Has<CurrentLoop>);
		Require<"FOC: Alignment in current mode needs the id current">(!Chain::template Has<CurrentLoop> || config.hasCurrent);
	}


	template<typename Chain, typename Bus>
	static constexpr void Init(const Chain& chain, Bus& bus) {
		using T = typename Chain::ValueType;
		const Config<T>& config = chain;
		Data<T, Chain>& data = LoopAccess::template DataOf<Alignment>(bus);
		data.ticks = config.ticks;
		data.remaining = config.ticks;
	}


	// While the procedure runs, the electrical angle is held at 0.75 turn; the last tick sets the zero offset to the mechanical angle.
	template<typename Chain, typename Bus>
	static constexpr void Step(const Chain& chain, LoopState<typename Chain::ValueType>& state, Bus& bus) {
		using T = typename Chain::ValueType;
		Data<T, Chain>& data = LoopAccess::template DataOf<Alignment>(bus);
		if (data.remaining == 0) {
			RestoreReferences<Chain>(data, bus);
			return;
		}
		if constexpr (Chain::template Has<CurrentLoop>) {
			const Config<T>& config = chain;
			state.theta = T(0);
			typename Chain::template Found<CurrentLoop>::template Data<T, Chain>& current =
				LoopAccess::template DataOf<typename Chain::template Found<CurrentLoop>>(bus);
			// A run that starts before the previous one is restored keeps the values saved by the previous run.
			if (!data.pending && data.remaining == data.ticks) {
				data.idReference = current.idReference;
				data.iqReference = current.iqReference;
			}
			current.idReference = config.idCurrent;
			current.iqReference = T(0);
			data.pending = true;
		} else {
			state.theta = T(0.75);
		}
		data.remaining--;
		if (data.remaining == 0) {
			SetZeroToMechanical<Chain>(bus);
		}
	}


	// The references the procedure held are restored on the first tick after it, so the last held tick still gives the vector.
	template<typename Chain, typename Data, typename Bus>
	static constexpr void RestoreReferences(Data& data, Bus& bus) {
		if constexpr (Chain::template Has<CurrentLoop>) {
			using T = typename Chain::ValueType;
			if (data.pending) {
				typename Chain::template Found<CurrentLoop>::template Data<T, Chain>& current =
					LoopAccess::template DataOf<typename Chain::template Found<CurrentLoop>>(bus);
				current.idReference = data.idReference;
				current.iqReference = data.iqReference;
				data.pending = false;
			}
		}
	}


	// The zero offset of the source in the loop becomes its mechanical angle. Both sources keep the same zero field.
	template<typename Chain, typename Bus>
	static constexpr void SetZeroToMechanical(Bus& bus) {
		using T = typename Chain::ValueType;
		if constexpr (Chain::template Has<AbsoluteSensor>) {
			AbsoluteSensor::Data<T, Chain>& source = LoopAccess::template DataOf<AbsoluteSensor>(bus);
			AbsoluteSensor::SetZero(source, source.mechanical);
		} else {
			ResolverAngle::Data<T, Chain>& source = LoopAccess::template DataOf<ResolverAngle>(bus);
			AbsoluteSensor::SetZero(source, source.mechanical);
		}
	}


	// The procedure starts again from its first tick.
	template<typename Bus>
	static constexpr void Reset(Bus& bus) {
		using T = typename Bus::ValueType;
		Data<T, typename Bus::Config>& data = LoopAccess::template DataOf<Alignment>(bus);
		data.remaining = data.ticks;
		if constexpr (Bus::Config::template Has<CurrentLoop>) {
			data.pending = false;
		}
	}
};


}


template<typename Self>
struct AlignmentApi {
	// The number of ticks the vector is held (a voltage path). The zero is set on the last of them.
	constexpr auto Alignment(uint32 ticks) const {
		using T = typename Self::ValueType;
		return Build(ticks, false, T(0));
	}


	// The number of ticks the id reference is held at the given current (a current path). The zero is set on the last of them.
	template<std::floating_point F>
	constexpr auto Alignment(uint32 ticks, F idCurrent) const {
		using T = typename Self::ValueType;
		double magnitude = static_cast<double>(idCurrent < F(0) ? -idCurrent : idCurrent);
		Require<"FOC: Alignment current is beyond the range of the number type">(magnitude <= NumberRange<T>::maxAbs);
		return Build(ticks, true, RealFrom<T>(idCurrent));
	}


private:
	template<typename Number>
	constexpr auto Build(uint32 ticks, bool hasCurrent, Number idCurrent) const {
		const Self& self = static_cast<const Self&>(*this);
		Require<"FOC: Alignment needs at least one tick">(ticks >= 1);
		if constexpr (Self::template Has<Tag::Alignment>) {
			Require<"FOC: Alignment is given twice">(false);
			return self;
		} else {
			typename Tag::Alignment::template Config<typename Self::ValueType> value;
			value.ticks = ticks;
			value.idCurrent = idCurrent;
			value.hasCurrent = hasCurrent;
			return self.template Add<Tag::Alignment>(value);
		}
	}
};


template<typename Self, typename T>
struct AlignmentRuntime {
	// The procedure runs again, from its first tick, on the next Resolve.
	Self& StartAlignment() {
		Self& self = static_cast<Self&>(*this);
		Tag::Alignment::Data<T, typename Self::Config>& data = LoopAccess::template DataOf<Tag::Alignment>(self);
		data.remaining = data.ticks;
		return self;
	}


	// True when the procedure has run all its ticks, so the zero offset is set.
	bool IsAligned() {
		Self& self = static_cast<Self&>(*this);
		Tag::Alignment::Data<T, typename Self::Config>& data = LoopAccess::template DataOf<Tag::Alignment>(self);
		return data.remaining == 0;
	}
};


// The setter of the current references (CurrentLoop.h). While the procedure holds the references, the value goes to the slot that the
// restore writes back; after the procedure the restore is cancelled, so the value the setter wrote is the one the loop keeps.
template<typename Chain, typename Bus, typename T>
bool AlignmentSetReference(Bus& bus, T id, T iq) {
	typename Tag::Alignment::template Data<T, Chain>& data = LoopAccess::template DataOf<Tag::Alignment>(bus);
	if (data.remaining == 0) {
		data.pending = false;
		return false;
	}
	if (!data.pending) {
		return false;
	}
	data.idReference = id;
	data.iqReference = iq;
	return true;
}


}
