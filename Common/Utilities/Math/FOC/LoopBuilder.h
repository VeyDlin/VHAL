#pragma once
#include <Utilities/CompileTime/Require.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <cstdint>
#include <type_traits>


// The configuration of a loop (FOC::LoopBuilder). A builder is a chain of module calls: its type is the set of the modules it
// holds, and the loop of Loop<Make> has a member, or a step, only for the modules of that set. A module that is not chosen has
// no code and no field in the image.
//
// The methods of a module are declared in the module's own header, as a template Api<Self> with one method per call. Loop.h
// lists the Api templates as the bases of Apis<Self>, which the builder derives from. The rules between modules are checked on
// the finished builder by each module's Validate, so the modules can be given in any order. Every message starts with "FOC: ".
namespace FOC {


// The part a module plays in the loop. A loop has one angle source, one torque path and one modulator; an option has none of these.
enum class Role {
	angle,
	torque,
	modulator,
	option
};


// The constants of a builder: the values the loop reads when it is built.
template<RealType T>
struct Settings {
	uint32 polePairs = 1;
	T zeroOffset = T(0); // mechanical angle at electrical angle zero, turns
};


// The base of every module tag: its role, and the checks of the module on the finished builder (none by default).
template<Role PlayedRole>
struct ModuleTag {
	static constexpr Role role = PlayedRole;


	template<typename Config>
	static constexpr void Validate(const Config&) {
	}
};


// Declared here, defined in Loop.h as the list of the module Api templates.
template<typename Self>
struct Apis;


// A chain of module calls. Each module method returns the builder with that module added. The number type is given once,
// here; a float literal of a method is converted to T by RealFrom.
template<RealType T, typename... Modules>
class LoopBuilder : public Apis<LoopBuilder<T, Modules...>> {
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

		constexpr int angles = (0 + ... + (Modules::role == Role::angle ? 1 : 0));
		constexpr int torques = (0 + ... + (Modules::role == Role::torque ? 1 : 0));
		constexpr int modulators = (0 + ... + (Modules::role == Role::modulator ? 1 : 0));

		Require<"FOC: the loop needs one angle source">(angles >= 1);
		Require<"FOC: one angle source">(angles <= 1);
		Require<"FOC: one torque path: VoltageMode or CurrentLoop">(torques == 1);
		Require<"FOC: the loop needs one modulator">(modulators >= 1);
		Require<"FOC: one modulator">(modulators <= 1);
		return true;
	}
};


}
