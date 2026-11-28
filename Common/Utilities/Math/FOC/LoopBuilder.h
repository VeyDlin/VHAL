#pragma once
#include <Utilities/CompileTime/Require.h>
#include <Utilities/Math/FOC/LoopState.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <cstdint>
#include <type_traits>


// The configuration of a loop (FOC::LoopBuilder). A builder is a chain of module calls: its type is the set of the modules it
// holds, and the loop of Loop<Make> has the methods, the setters, the data and the steps of those modules only. A module that is
// not chosen has no code and no field in the image.
//
// A module is one header. Its tag (a struct in namespace FOC::Tag, derived from ModuleTag) carries its role, its checks on the
// finished builder (Validate), its initial data (Init), its tick (Step), and four nested templates: Builder<Self>, the builder
// methods of the module; Runtime<Self, T>, the setters of the loop that the module declares; and Data<T, Config>, the run-time
// values of the module, which the loop holds as a protected base. The builder methods of every module are listed once in FOC.h
// (ModuleList); the setters, the data and the steps come from the modules that are in the chain, so Loop.h names no module.
namespace FOC {


// The part a module plays in the loop. The steps run in the order of the roles: the angle source first, then sensing, the loops,
// the torque path, the modulation and the bus. An option has no step of its own.
enum class Role {
	angleSource,
	sensing,
	loops,
	torque,
	modulation,
	bus,
	option
};


// The constants of a builder: the values the loop reads when it is built. They are constants of the loop type, not data of an object.
template<RealType T>
struct Settings {
	uint32 polePairs = 1;
	T zeroOffset = T(0); // mechanical angle at electrical angle zero, turns: the initial value of the zero
	bool fastTrig = false; // the float sine and cosine of FastTrig.h instead of the library
};


// The base of every module tag: its role, its checks on the finished builder, its initial data, its tick, its methods and its
// run-time values. The defaults do nothing and hold nothing. Module is the tag itself: each base is then its own type, so a loop can
// hold several tags of one role.
template<Role PlayedRole, typename Module>
struct ModuleTag {
	static constexpr Role role = PlayedRole;


	template<typename Config>
	static constexpr void Validate(const Config&) {
	}


	template<RealType T, typename Storage>
	static constexpr void Init(const Settings<T>&, Storage&) {
	}


	template<RealType T, typename Storage>
	static constexpr void Step(const Settings<T>&, LoopState<T>&, Storage&) {
	}


	template<typename Self>
	struct Builder {
	};


	template<typename Self, typename Value>
	struct Runtime {
	};


	template<RealType T, typename Config>
	struct Data {
	};
};


// The builder methods of all modules, as bases of LoopBuilder. Defined in FOC.h, which lists the modules.
template<typename Self>
struct BuilderApis;


// The access of the module APIs and of the builder to the state and the data of a loop. The loop befriends it, so no other code
// reaches the protected and private members of a loop.
struct LoopAccess {
	template<typename Loop>
	static constexpr LoopState<typename Loop::ValueType>& State(Loop& loop) {
		return loop.state;
	}


	// The data of one module, a protected base of the loop.
	template<typename Module, typename Loop>
	static constexpr typename Module::template Data<typename Loop::ValueType, typename Loop::Config>& DataOf(Loop& loop) {
		return loop;
	}
};


// A chain of module calls. Each module method returns the builder with that module added. The number type is given once,
// here; a float literal of a method is converted to T by RealFrom.
template<RealType T, typename... Modules>
class LoopBuilder : public BuilderApis<LoopBuilder<T, Modules...>> {
public:
	using ValueType = T;


	// True when the builder holds the module.
	template<typename Module>
	static constexpr bool Has = (std::is_same_v<Module, Modules> || ...);


	Settings<T> settings;


	constexpr LoopBuilder() = default;


	constexpr explicit LoopBuilder(Settings<T> values) : settings(values) {
	}


	// The builder with one more module. A module method gives the settings it changes.
	template<typename Module>
	constexpr LoopBuilder<T, Modules..., Module> Add(Settings<T> next) const {
		return LoopBuilder<T, Modules..., Module>(next);
	}


	// The rules of the modules, on the finished builder. Each Require names the module that is missing or in the way.
	constexpr bool Check() const {
		// The module rules come first, so that a module's message is the first one a refused chain shows.
		(Modules::Validate(*this), ...);

		constexpr int angles = (0 + ... + (Modules::role == Role::angleSource ? 1 : 0));
		constexpr int torques = (0 + ... + (Modules::role == Role::torque ? 1 : 0));
		constexpr int modulators = (0 + ... + (Modules::role == Role::modulation ? 1 : 0));

		Require<"FOC: the loop needs one angle source">(angles >= 1);
		Require<"FOC: one angle source">(angles <= 1);
		Require<"FOC: one torque path: VoltageMode or CurrentLoop">(torques == 1);
		Require<"FOC: the loop needs one modulator">(modulators >= 1);
		Require<"FOC: one modulator">(modulators <= 1);
		return true;
	}


	// The initial data of the modules, when a loop is built.
	template<typename Loop>
	static constexpr void InitData(Loop& loop, const Settings<T>& values) {
		(InitModule<Modules>(loop, values), ...);
	}


	// One tick of the chain: the steps of the modules, in the order of the roles.
	template<typename Loop>
	static void RunTick(Loop& loop, const Settings<T>& values, LoopState<T>& state) {
		RunRole<Role::angleSource>(loop, values, state);
		RunRole<Role::sensing>(loop, values, state);
		RunRole<Role::loops>(loop, values, state);
		RunRole<Role::torque>(loop, values, state);
		RunRole<Role::modulation>(loop, values, state);
		RunRole<Role::bus>(loop, values, state);
	}


private:
	template<typename Module, typename Loop>
	static constexpr void InitModule(Loop& loop, const Settings<T>& values) {
		Module::template Init<T>(values, LoopAccess::template DataOf<Module>(loop));
	}


	template<Role Played, typename Module, typename Loop>
	static void RunModule(Loop& loop, const Settings<T>& values, LoopState<T>& state) {
		if constexpr (Module::role == Played) {
			Module::template Step<T>(values, state, LoopAccess::template DataOf<Module>(loop));
		}
	}


	template<Role Played, typename Loop>
	static void RunRole(Loop& loop, const Settings<T>& values, LoopState<T>& state) {
		(RunModule<Played, Modules>(loop, values, state), ...);
	}
};


// The setters of a loop, from the modules in its configuration.
template<typename Self, typename Config>
struct RuntimeBases;


template<typename Self, RealType T, typename... Modules>
struct RuntimeBases<Self, LoopBuilder<T, Modules...>> : Modules::template Runtime<Self, T>... {
};


// The run-time values of a loop, from the modules in its configuration. The loop holds them as a protected base.
template<typename Config>
struct DataBases;


template<RealType T, typename... Modules>
struct DataBases<LoopBuilder<T, Modules...>> : Modules::template Data<T, LoopBuilder<T, Modules...>>... {
};


}
