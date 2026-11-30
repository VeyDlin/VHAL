#pragma once
#include <Utilities/Math/FOC/LoopBuilder.h>
#include <Utilities/Math/FOC/LoopState.h>


// The electrical angle that the speed and the decoupling differentiate. Without the angle handover it is the loop's angle, state.theta.
// The modules that take a difference of consecutive angles (SpeedLoop, SpeedScale, the decoupling of CurrentLoop, the speed of
// FieldWeakening) read it, so a joined angle with an offset ramp enters no speed.
//
// The handover (Modules/Angle/Handover.h) defines the angle from its first joining tick on, and it is declared here, beside the
// modules that read it, as AlignmentSetReference is beside CurrentLoop.
namespace FOC {


namespace Tag {


struct Handover;


}


// The angle the modules differentiate in this tick, in turns: the handover's measured angle once it has joined, otherwise the loop's angle.
template<typename Chain, typename Bus, RealType T>
T MeasuredAngle(const LoopState<T>& state, Bus& bus) {
	if constexpr (Chain::template Has<Tag::Handover>) {
		typename Chain::template Found<Tag::Handover>::template Data<T, Chain>& handover =
			LoopAccess::template DataOf<typename Chain::template Found<Tag::Handover>>(bus);
		if (handover.measuring) {
			return handover.measured;
		}
	}
	return state.theta;
}


}
