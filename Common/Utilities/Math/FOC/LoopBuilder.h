#pragma once
#include <Utilities/CompileTime/Require.h>
#include <Utilities/Math/FOC/LoopState.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <type_traits>


// The configuration of a loop (FOC::LoopBuilder). A builder is a chain of module calls: its type is the set of the modules it
// holds, and the loop of Loop<Make> has the methods, the setters, the data and the steps of those modules only. A module that is
// not chosen has no code and no field in the image.
//
// Each module keeps its own types, and the builder and the loop aggregate them. A module's tag (a struct in namespace FOC::Tag,
// derived from ModuleTag) carries: its role; Config<T>, its build-time values, a base of the builder; Data<T, Chain>, its run-time
// values, a protected base of the loop; Builder<Self>, its builder methods; Runtime<Self, T>, its setters; and the static functions
// Validate (its rules on the finished chain), Init (its initial data), Step (its tick), Reset and Finite. No module adds a field to
// a shared struct. The steps of one role run in the order of ModuleList (FOC.h), whatever the order of the calls.
namespace FOC {


namespace Tag {


struct Handover;


}


// The part a module plays in the loop. The steps run in the order of the roles: the currents first, then the angle source, the angle
// join, sensing, the loops, the torque path, the modulation and the bus. An option has no step of its own.
enum class Role {
	currents,
	angleSource,
	angleJoin,
	sensing,
	loops,
	torque,
	modulation,
	bus,
	option
};


// The base of every module tag. Module is the tag itself: each base is then its own type, so a loop can hold several tags of one
// role. The defaults hold nothing and do nothing.
template<Role PlayedRole, typename Module>
struct ModuleTag {
	static constexpr Role role = PlayedRole;

	// True for the angle source that starts the drive (OpenLoop); an angle source that is not a start source runs the loop (the run source).
	static constexpr bool startSource = false;


	// The build-time values of the module. Chain is the builder; Config<T> is a base of it.
	template<RealType T>
	struct Config {
	};


	// The run-time values of the module, held by the loop. Chain is the builder that gives the module its shape.
	template<RealType T, typename Chain>
	struct Data {
	};


	template<typename Chain>
	static constexpr void Validate(const Chain&) {
	}


	template<typename Chain, typename Bus>
	static constexpr void Init(const Chain&, Bus&) {
	}


	template<typename Chain, typename Bus>
	static constexpr void Step(const Chain&, LoopState<typename Chain::ValueType>&, Bus&) {
	}


	template<typename Bus>
	static constexpr void Reset(Bus&) {
	}


	// Called when the loop starts again after Stop: the memory of the last tick is not used by the first tick.
	template<typename Bus>
	static constexpr void Restart(Bus&) {
	}


	// Called by a tick that does not step the loop (a stopped loop, or a non-finite input): the readouts of the last tick are cleared.
	template<typename Bus>
	static constexpr void Halt(Bus&) {
	}


	template<typename Bus>
	static constexpr bool Finite(Bus&) {
		return true;
	}


	template<typename Self>
	struct Builder {
	};


	template<typename Self, RealType T>
	struct Runtime {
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


	// The data of one module of a loop that is read only.
	template<typename Module, typename Loop>
	static constexpr const typename Module::template Data<typename Loop::ValueType, typename Loop::Config>& ConstDataOf(const Loop& loop) {
		return loop;
	}
};


// The first of the candidates that is Base or derives from it; void when none is.
template<typename Base, typename... Candidates>
struct FirstDerived {
	using type = void;
};


template<typename Base, typename Candidate, typename... Rest>
struct FirstDerived<Base, Candidate, Rest...> {
	using type = std::conditional_t<std::is_base_of_v<Base, Candidate>, Candidate, typename FirstDerived<Base, Rest...>::type>;
};


// A chain of module calls. Each module method returns the builder with that module added and its configuration set. The number
// type is given once, here; a float literal of a method is converted to T by RealFrom.
template<RealType T, typename... Modules>
class LoopBuilder : public BuilderApis<LoopBuilder<T, Modules...>>, public Modules::template Config<T>... {
public:
	using ValueType = T;


	// True when the builder holds the module, or a module derived from it: a parameterized module derives from its ModuleList tag.
	template<typename Module>
	static constexpr bool Has = (std::is_base_of_v<Module, Modules> || ...);


	// The module of the chain that is Base or derives from it: the parameterized type that the chain holds for a ModuleList tag.
	template<typename Base>
	using Found = typename FirstDerived<Base, Modules...>::type;


	constexpr LoopBuilder() = default;


	// The builder with one more module, and the configuration of that module. The configurations of the modules already held are
	// copied, so a method adds its values and keeps the others.
	template<typename Module>
	constexpr LoopBuilder<T, Modules..., Module> Add(const typename Module::template Config<T>& value) const {
		LoopBuilder<T, Modules..., Module> next;
		(CopyConfig<Modules>(*this, next), ...);
		static_cast<typename Module::template Config<T>&>(next) = value;
		return next;
	}


	// The rules of the modules, on the finished builder. Each Require names the module that is missing or in the way.
	constexpr bool Check() const {
		// The module rules come first, so that a module's message is the first one a refused chain shows.
		(Modules::Validate(*this), ...);

		constexpr int angles = (0 + ... + (Modules::role == Role::angleSource ? 1 : 0));
		constexpr int starts = (0 + ... + (Modules::role == Role::angleSource && Modules::startSource ? 1 : 0));
		constexpr int torques = (0 + ... + (Modules::role == Role::torque ? 1 : 0));
		constexpr int modulators = (0 + ... + (Modules::role == Role::modulation ? 1 : 0));

		Require<"FOC: the loop needs one angle source">(angles >= 1);
		if constexpr (Has<Tag::Handover>) {
			// With a handover the chain holds a start source and a run source, and no other angle source.
			Require<"FOC: Handover needs a start source (OpenLoop) and a run source">(starts == 1 && angles == 2);
		} else {
			Require<"FOC: one angle source">(angles <= 1);
		}
		Require<"FOC: one torque path: VoltageMode or CurrentLoop">(torques == 1);
		Require<"FOC: the loop needs one modulator">(modulators >= 1);
		Require<"FOC: one modulator">(modulators <= 1);
		return true;
	}


	// The initial data of the modules, when a loop is built.
	template<typename Bus>
	static constexpr void InitData(Bus& bus, const LoopBuilder& chain) {
		(Modules::Init(chain, bus), ...);
	}


	// The run-time values back to their reset values.
	template<typename Bus>
	static constexpr void ResetAll(Bus& bus) {
		(Modules::Reset(bus), ...);
	}


	template<typename Bus>
	static constexpr void RestartAll(Bus& bus) {
		(Modules::Restart(bus), ...);
	}


	template<typename Bus>
	static constexpr void HaltAll(Bus& bus) {
		(Modules::Halt(bus), ...);
	}


	// True when every module's run-time inputs are finite.
	template<typename Bus>
	static constexpr bool AllFinite(Bus& bus) {
		return (... && Modules::Finite(bus));
	}


private:
	template<typename Module, typename Source, typename Destination>
	static constexpr void CopyConfig(const Source& source, Destination& destination) {
		static_cast<typename Module::template Config<T>&>(destination) = static_cast<const typename Module::template Config<T>&>(source);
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
