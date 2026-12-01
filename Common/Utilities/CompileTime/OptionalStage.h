#pragma once
#include <type_traits>


// An optional stage: a member of a class that is present only when its flag is on. OptionalStage<On, Stage> is Stage when On is true, and
// an empty type when it is false, so the member has no storage when the stage is off. With [[no_unique_address]] an empty stage takes no
// space, and the empty stages of two members of different stage types may share an address:
//
//     [[no_unique_address]] OptionalStage<hasBias, MahonyDetail::Bias<Type>> gyroBias;
//
// The empty stage takes any arguments and ignores them, so a stage with a constructor is initialized in the same way whether it is on or
// off. A name of the stage that is off is not in the empty type, so reading it is refused at compile time, and a use is in an if constexpr
// or a requires clause, which is not instantiated when the stage is off.
template<typename Stage>
struct EmptyStage {
	constexpr EmptyStage() = default;


	template<typename... Args>
	constexpr EmptyStage(Args&&...) {
	}
};


template<bool On, typename Stage>
using OptionalStage = std::conditional_t<On, Stage, EmptyStage<Stage>>;
