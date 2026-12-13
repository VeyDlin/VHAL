#pragma once
#include <concepts>


namespace Robotics {


// A point of a plane: the coordinates in the units of the caller (metres for a path, the knot values of a spline).
template<std::floating_point T>
struct PlanePoint {
	T x{};
	T y{};
};


}
