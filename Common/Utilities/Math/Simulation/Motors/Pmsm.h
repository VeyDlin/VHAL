#pragma once
#include <Utilities/CompileTime/Require.h>
#include <Utilities/Math/Simulation/Angles.h>
#include <cmath>
#include <concepts>
#include <cstddef>


// Permanent-magnet synchronous motor in the amplitude-invariant dq frame. The states are the d and q currents and the electrical
// angle. The machine is a surface machine when Ld equals Lq. The equations are the dq model of a permanent-magnet machine
// (Krause, Wasynczuk, Sudhoff and Pekarek, Analysis of Electric Machinery and Drive Systems, the dq model in the amplitude-invariant
// form):
//
//   vd = Rs id + Ld d(id)/dt - we Lq iq
//   vq = Rs iq + Lq d(iq)/dt + we (Ld id + psi)
//   Te = 1.5 p (psi iq + (Ld - Lq) id iq)
//   we = p wm,  d(thetaE)/dt = we
//
// The voltage is the command of the block, or the voltage that an inverter applied to it. The rotor speed comes from the bus.
// A stationary-frame voltage (SetStationaryVoltage) is held in the stator frame over a step: each stage of the integrator turns it into
// dq at the stage's own electrical angle, vd = alpha cos theta + beta sin theta and vq = beta cos theta - alpha sin theta, so the
// integration sees the physical hold of an inverter (the alpha-beta voltage is constant, the dq voltage rotates with the rotor).
namespace Simulation {


template<std::floating_point T>
class Pmsm {
public:
	struct Parameters {
		T resistance = 0;          // stator resistance per phase, ohm
		T ld = 0;                  // d-axis inductance, H
		T lq = 0;                  // q-axis inductance, H
		T psi = 0;                 // peak flux linkage of the magnet, Wb
		std::size_t polePairs = 0; // p
	};


	struct Signals {
		T voltageD = 0;
		T voltageQ = 0;
		T currentD = 0;
		T currentQ = 0;
		T thetaE = 0;
		T torque = 0;
	};


	static constexpr std::size_t states = 3;
	static constexpr int stage = 0;


private:
	Parameters parameters;
	T commandD = 0;
	T commandQ = 0;
	T stationaryAlpha = 0;
	T stationaryBeta = 0;
	bool stationary = false;
	T initialD = 0;
	T initialQ = 0;
	Signals latched;


public:
	constexpr Pmsm() = default;


	constexpr explicit Pmsm(Parameters value) : parameters(value) {
	}


	// The voltage command in the dq frame, V. It replaces a stationary-frame voltage.
	constexpr void SetVoltageCommand(T vd, T vq) {
		commandD = vd;
		commandQ = vq;
		stationary = false;
	}


	// The stationary-frame voltage, V, held over the next steps (see the file comment). It replaces a dq command.
	constexpr void SetStationaryVoltage(T alpha, T beta) {
		stationaryAlpha = alpha;
		stationaryBeta = beta;
		stationary = true;
	}


	// The d and q currents, A, at the start of the run. The plant takes them in its Initialize, so the value is set on the block of the
	// builder before the plant is built.
	constexpr void SetInitialCurrents(T d, T q) {
		initialD = d;
		initialQ = q;
	}


	// Checks the parameters when the chain is complete.
	constexpr void Validate() const {
		Require<"Simulation: the d-axis inductance must be positive">(parameters.ld > static_cast<T>(0));
		Require<"Simulation: the q-axis inductance must be positive">(parameters.lq > static_cast<T>(0));
		Require<"Simulation: the pole pair count must be positive">(parameters.polePairs > 0);
	}


	template<typename Bus>
	constexpr void Publish(const T* state, Bus& bus) const {
		if (stationary) {
			// The stage's own electrical angle: the dq voltage of the stationary one, rotated by the state's angle.
			const T theta = state[2];
			const T cosTheta = std::cos(theta);
			const T sinTheta = std::sin(theta);
			bus.voltageD = stationaryAlpha * cosTheta + stationaryBeta * sinTheta;
			bus.voltageQ = stationaryBeta * cosTheta - stationaryAlpha * sinTheta;
		} else {
			bus.voltageD = commandD;
			bus.voltageQ = commandQ;
		}
		bus.currentD = state[0];
		bus.currentQ = state[1];
		bus.thetaE = state[2];
		bus.torque = static_cast<T>(1.5) * static_cast<T>(parameters.polePairs)
			* (parameters.psi * state[1] + (parameters.ld - parameters.lq) * state[0] * state[1]);
	}


	template<typename Bus>
	constexpr void Derivative(const T* state, const Bus& bus, T* derivative) const {
		const T id = state[0];
		const T iq = state[1];
		const T electricalSpeed = static_cast<T>(parameters.polePairs) * bus.speed;

		derivative[0] = (bus.voltageD - parameters.resistance * id + electricalSpeed * parameters.lq * iq) / parameters.ld;
		derivative[1] = (bus.voltageQ - parameters.resistance * iq - electricalSpeed * (parameters.ld * id + parameters.psi)) / parameters.lq;
		derivative[2] = electricalSpeed;
	}


	constexpr void Initialize(T* state) const {
		state[0] = initialD;
		state[1] = initialQ;
	}


	template<typename Bus>
	void Latch(const Bus& bus) {
		latched.currentD = bus.currentD;
		latched.currentQ = bus.currentQ;
		latched.thetaE = bus.thetaE;
		latched.torque = bus.torque;
	}


	// The d and q currents, A, at the end of the last period.
	constexpr T CurrentD() const {
		return latched.currentD;
	}


	constexpr T CurrentQ() const {
		return latched.currentQ;
	}


	// The electrical angle, rad, wrapped to [0, 2 pi) by the caller when a sensor needs it.
	constexpr T ThetaE() const {
		return latched.thetaE;
	}


	// The electromagnetic torque, N m.
	constexpr T Torque() const {
		return latched.torque;
	}
};


}
