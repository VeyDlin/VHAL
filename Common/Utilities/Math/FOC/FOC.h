#pragma once
#include <Utilities/CompileTime/TypeList.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Math/FOC/LoopBuilder.h>
#include <Utilities/Math/FOC/Modules/Angle/AbsoluteSensor.h>
#include <Utilities/Math/FOC/Modules/Modulation/SinePwm.h>
#include <Utilities/Math/FOC/Modules/Angle/Alignment.h>
#include <Utilities/Math/FOC/Modules/Angle/OpenLoop.h>
#include <Utilities/Math/FOC/Modules/Angle/ResolverAngle.h>
#include <Utilities/Math/FOC/Modules/Angle/SensorlessSmo.h>
#include <Utilities/Math/FOC/Modules/Angle/Handover.h>
#include <Utilities/Math/FOC/Modules/Option/LibraryTrig.h>
#include <Utilities/Math/FOC/Modules/Torque/VoltageMode.h>
#include <Utilities/Math/FOC/Modules/Modulation/SpaceVector.h>
#include <Utilities/Math/FOC/Modules/Bus/BusCompensation.h>
#include <Utilities/Math/FOC/Modules/Sensing/CurrentSense.h>
#include <Utilities/Math/FOC/Modules/Option/Decoupling.h>
#include <Utilities/Math/FOC/Modules/Torque/CurrentLoop.h>
#include <Utilities/Math/FOC/Modules/Outer/Position.h>
#include <Utilities/Math/FOC/Modules/Outer/SpeedLoop.h>
#include <Utilities/Math/FOC/Modules/Outer/SpeedScale.h>
#include <Utilities/Math/FOC/Modules/Field/Mtpa.h>
#include <Utilities/Math/FOC/Modules/Field/FieldWeakening.h>


// The umbrella of the loop modules. A new module is one header in Modules/, one include line here, and one line in ModuleList
// below. The builder then has its methods, and the loops configured with it have its setters, data and steps.
namespace FOC {


// The modules, each by its tag. The order of the list is the order of the steps within a role.
using ModuleList = TypeList::List<
	Tag::AbsoluteSensor,
	Tag::ZeroOffset,
	Tag::VoltageMode,
	Tag::SinePwm,
	Tag::LibraryTrig,
	Tag::SpaceVector,
	Tag::BusCompensation,
	Tag::CurrentSense,
	Tag::CurrentLoop,
	Tag::Decoupling,
	Tag::Position,
	Tag::SpeedLoop,
	Tag::SpeedScale,
	Tag::FieldWeakening,
	Tag::Mtpa,
	Tag::ResolverAngle,
	Tag::OpenLoop,
	Tag::SensorlessSmo,
		Tag::Handover,
	Tag::Alignment>;


template<typename Self, typename List>
struct BuilderBases;


template<typename Self, typename... Modules>
struct BuilderBases<Self, TypeList::List<Modules...>> : Modules::template Builder<Self>... {
};


// The builder methods of every module of ModuleList. LoopBuilder derives from it.
template<typename Self>
struct BuilderApis : BuilderBases<Self, ModuleList> {
};


// The modules of a chain, visited in the order of the list: the steps of one role run in this order whatever the order of the
// builder calls. Step is a callable template: step.template operator()<Tag>() is called for each chosen module of the role.
template<typename Chain, typename List>
struct StepOrder;


template<typename Chain, typename... Tags>
struct StepOrder<Chain, TypeList::List<Tags...>> {
	template<Role Played, typename Step>
	static constexpr void Run(Step& step) {
		(RunOne<Played, Tags>(step), ...);
	}


	// One tick: the steps of every role, in the order of the roles.
	template<typename Step>
	static _AInline constexpr void Tick(Step& step) {
		Run<Role::currents>(step);
		Run<Role::angleSource>(step);
		Run<Role::angleJoin>(step);
		Run<Role::sensing>(step);
		Run<Role::loops>(step);
		Run<Role::torque>(step);
		Run<Role::modulation>(step);
		Run<Role::bus>(step);
	}


	template<typename Step>
	static constexpr void All(Step& step) {
		(AllOne<Tags>(step), ...);
	}


private:
	template<Role Played, typename Tag, typename Step>
	static constexpr void RunOne(Step& step) {
		if constexpr (Chain::template Has<Tag> && Tag::role == Played) {
			step.template operator()<typename Chain::template Found<Tag>>();
		}
	}


	template<typename Tag, typename Step>
	static constexpr void AllOne(Step& step) {
		if constexpr (Chain::template Has<Tag>) {
			step.template operator()<typename Chain::template Found<Tag>>();
		}
	}
};


}
