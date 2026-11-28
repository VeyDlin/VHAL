#pragma once
#include <Utilities/CompileTime/TypeList.h>
#include <Utilities/Math/FOC/LoopBuilder.h>
#include <Utilities/Math/FOC/Modules/Angle/AbsoluteSensor.h>
#include <Utilities/Math/FOC/Modules/Modulation/SinePwm.h>
#include <Utilities/Math/FOC/Modules/Option/FastTrig.h>
#include <Utilities/Math/FOC/Modules/Torque/VoltageMode.h>


// The umbrella of the loop modules. A new module is one header in Modules/ and its tag in ModuleList below: the builder then has
// its methods, and the loops configured with it have its steps and setters, with no edit of Loop.h.
namespace FOC {


// The modules, each by its tag. A module's Builder<Self> gives the methods on the builder; its Runtime<Self> gives the setters of
// a loop that has it, and its step runs in the order of its role.
using ModuleList = TypeList::List<
	Tag::AbsoluteSensor,
	Tag::ZeroOffset,
	Tag::VoltageMode,
	Tag::SinePwm,
	Tag::FastTrig>;


template<typename Self, typename List>
struct BuilderBases;


template<typename Self, typename... Modules>
struct BuilderBases<Self, TypeList::List<Modules...>> : Modules::template Builder<Self>... {
};


// The builder methods of every module of ModuleList. LoopBuilder derives from it.
template<typename Self>
struct BuilderApis : BuilderBases<Self, ModuleList> {
};


}
