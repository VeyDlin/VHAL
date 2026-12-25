#pragma once
#include <Utilities/CompileTime/BuilderFunction.h>
#include <Utilities/Math/Pid/Controller.h>
#include <cstddef>
#include <type_traits>


// A cascade of controllers: the outer controller runs once every Ratio calls of the cascade, and its output is the reference of the
// inner level. The inner level runs at every call. The cascade is called at the tick rate of its innermost level: the outer level runs
// at tick / Ratio, so a fixed-rate outer level must have that rate (checked at compile time), and a variable-rate level is set by
// SetTickFrequency.
//
// Cascade<Position, Cascade<Speed, Current, 4>, 10> is three levels: Level<0>() is Position, Level<1>() is Speed and Level<2>() is
// Current. The output of the cascade is the output of its innermost level.
namespace Pid {


template<typename Outer, typename Inner, uint32 Ratio>
class Cascade;


namespace Detail {


template<typename Node>
struct IsCascade : std::false_type {
};


template<typename Outer, typename Inner, uint32 Ratio>
struct IsCascade<Cascade<Outer, Inner, Ratio>> : std::true_type {
};


// The controller type at a flattened level index (0 is the outermost level).
template<typename Node, std::size_t Index>
struct LevelOf;


template<auto Make, std::size_t Index>
struct LevelOf<Controller<Make>, Index> {
	static_assert(Index == 0, "PID: the cascade has no level with this index");
	using type = Controller<Make>;
};


template<typename Outer, typename Inner, uint32 Ratio, std::size_t Index>
struct LevelOf<Cascade<Outer, Inner, Ratio>, Index> {
	using type = std::conditional_t<Index == 0, Outer, typename LevelOf<Inner, (Index == 0 ? 0 : Index - 1)>::type>;
};


// The tick rate of a cascade whose innermost level has a fixed rate, or zero when the innermost level is variable.
template<typename Node>
constexpr uint32 FixedTickOf() {
	if constexpr (IsCascade<Node>::value) {
		return FixedTickOf<typename Node::InnerType>();
	} else {
		return Node::FixedRate();
	}
}


// True when the fixed rate of the outer level is the tick divided by Ratio, or when one of the rates is variable.
template<typename Outer, typename Inner, uint32 Ratio>
constexpr bool FixedRatesFit() {
	uint32 tick = FixedTickOf<Inner>();
	return tick == 0 || Outer::FixedRate() == 0 || Outer::FixedRate() * Ratio == tick;
}


}


template<typename Outer, typename Inner, uint32 Ratio>
class Cascade {
public:
	static_assert(Ratio > 0, "PID: a cascade needs a Ratio of one or more");
	static_assert(std::is_same_v<typename Outer::Type, typename Inner::Type>, "PID: the levels of a cascade have one number type");

	using Type = typename Outer::Type;
	using InnerType = Inner;


	// The controller of level Index: 0 is the outermost, and the innermost has the highest index.
	template<std::size_t Index>
	typename Detail::LevelOf<Cascade, Index>::type& Level() {
		if constexpr (Index == 0) {
			return outer;
		} else {
			return inner.template Level<Index - 1>();
		}
	}


	// The reference of the outermost level. It is taken at the calls that run the outer level.
	Cascade& SetReference(Type value) {
		outer.SetReference(value);
		return *this;
	}


	// One call of the cascade: the outer level runs when the phase is zero, its output becomes the reference of the inner level, and
	// the inner level runs.
	Cascade& Resolve() {
		if (phase == 0) {
			outer.Resolve();
			inner.SetReference(outer.Get());
		}
		inner.Resolve();
		phase = (phase + 1) % Ratio;
		return *this;
	}


	// The output of the innermost level.
	Type Get() const {
		return inner.Get();
	}


	// The tick rate of the cascade. The innermost level takes it, and the outer level takes tick / Ratio when it is variable.
	// Every variable level is checked before any is set: the first refusal is returned, and nothing is applied. A tick below Ratio gives the
	// outer level a rate of zero, which is refused (invalidParameter).
	ResultStatus SetTickFrequency(uint32 hertz) {
		ResultStatus status = CheckTickFrequency(hertz);
		if (status != ResultStatus::ok) {
			return status;
		}
		if constexpr (Detail::IsCascade<Inner>::value) {
			inner.SetTickFrequency(hertz);
		} else if constexpr (Inner::template Has<Tag::VariableRate>) {
			inner.SetSamplingFrequency(hertz);
		}
		if constexpr (Outer::template Has<Tag::VariableRate>) {
			outer.SetSamplingFrequency(hertz / Ratio);
		}
		return ResultStatus::ok;
	}


	// The first refusal of the levels for a tick, from the outermost level, without applying anything.
	ResultStatus CheckTickFrequency(uint32 hertz) const {
		if constexpr (Outer::template Has<Tag::VariableRate>) {
			ResultStatus status = outer.CheckSamplingFrequency(hertz / Ratio);
			if (status != ResultStatus::ok) {
				return status;
			}
		}
		if constexpr (Detail::IsCascade<Inner>::value) {
			return inner.CheckTickFrequency(hertz);
		} else if constexpr (Inner::template Has<Tag::VariableRate>) {
			return inner.CheckSamplingFrequency(hertz);
		} else {
			return ResultStatus::ok;
		}
	}


	Cascade& Reset() {
		outer.Reset();
		inner.Reset();
		phase = 0;
		return *this;
	}


private:
	static_assert(!Detail::IsCascade<Outer>::value, "PID: the outer level of a cascade is one controller");
	static_assert(
		Detail::FixedRatesFit<Outer, Inner, Ratio>(),
		"PID: the fixed rate of the outer level times Ratio is the tick of the inner levels");


	Outer outer;
	Inner inner;
	uint32 phase = 0;
};


}
