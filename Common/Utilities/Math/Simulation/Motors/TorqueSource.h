#pragma once
#include <concepts>
#include <cstddef>


// A torque-driven input: a plant block that stands in for a motor. The command is the drive torque the rotor receives, N m, and it
// holds until it is set again. A chain of a TorqueSource and a Rotor closes a loop on torque without a motor model; a load, a road
// or a two-mass shaft takes the place of the Rotor in the same way. The block has no states.
namespace Simulation {


template<std::floating_point T>
class TorqueSource {
public:
	struct Signals {
		T torque = 0;
	};


	static constexpr std::size_t states = 0;
	static constexpr int stage = 0;


private:
	T command = 0;


public:
	constexpr TorqueSource() = default;


	// The drive torque, N m.
	constexpr void SetCommand(T value) {
		command = value;
	}


	constexpr T Command() const {
		return command;
	}


	template<typename Bus>
	constexpr void Publish(const T*, Bus& bus) const {
		bus.torque = command;
	}


	template<typename Bus>
	constexpr void Derivative(const T*, const Bus&, T*) const {
	}


	constexpr void Initialize(T*) const {
	}
};


}
