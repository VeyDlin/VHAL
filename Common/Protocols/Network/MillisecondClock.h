#pragma once
#include <Utilities/DataTypes.h>
#include <concepts>


// The clock of the builders: Clock<&fn>() takes a function that returns milliseconds as uint32 or as uint64, for example System::GetMs().
// The stacks read a uint32 and take wrap-safe differences of it (Utilities/Time/Ticks.h). A uint64 clock is therefore cut to its low 32
// bits, and every difference of two readings stays right across the wrap, which is about 49 days. A uint32 clock is used as it is.
namespace MillisecondClockDetail {


template <auto (*Fn)()>
concept Source = std::same_as<decltype(Fn()), uint32> || std::same_as<decltype(Fn()), uint64>;


template <auto (*Fn)()>
constexpr uint32 LowBits() {
	return static_cast<uint32>(Fn());
}


}


// The function that a builder stores: Fn itself for a uint32 clock, and a function that cuts the value to 32 bits for a uint64 one.
template <auto (*Fn)()>
requires MillisecondClockDetail::Source<Fn>
constexpr uint32 (*MillisecondClock())() {
	if constexpr (std::same_as<decltype(Fn()), uint32>) {
		return Fn;
	} else {
		return &MillisecondClockDetail::LowBits<Fn>;
	}
}
