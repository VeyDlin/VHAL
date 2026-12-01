#pragma once
#include <concepts>


namespace Robotics {


// A planar pose: the position of the body in the plane (metres) and its heading (turns, W4).
template<std::floating_point T>
struct PlanarPose {
	T x{};
	T y{};
	T theta{};
};


}
