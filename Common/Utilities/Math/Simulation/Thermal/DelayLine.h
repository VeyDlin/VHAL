#pragma once
#include <Utilities/Math/Signal/DelayLine.h>
#include <concepts>
#include <cstddef>


// The transport delay of the thermal block, a Signal::DelayLine.
namespace Simulation {


template<std::floating_point T, std::size_t Capacity>
using DelayLine = Signal::DelayLine<T, Capacity>;


}
