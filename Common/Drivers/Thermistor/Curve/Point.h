#pragma once
#include <concepts>


namespace Thermistor {


// One datasheet point: a temperature in degrees Celsius and the resistance in ohms that the part has there.
template<std::floating_point Type>
struct Point {
	Type celsius;
	Type ohms;
};


}
