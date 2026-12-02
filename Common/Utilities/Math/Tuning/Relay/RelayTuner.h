#pragma once
#include <VHAL.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Math/Finite.h>
#include <Utilities/Math/Tuning/Relay/Builder.h>
#include <Utilities/Math/Tuning/Ultimate.h>
#include <cmath>
#include <concepts>
#include <numbers>


namespace Tuning {


// The state of a run: running until its counted cycles are complete (done), until the timeout, or until it is aborted.
enum class RelayState {
	running,
	done,
	timeout,
	aborted
};


// The output of one step: the command that goes to the plant, and the state after the step.
template<std::floating_point RealType>
struct RelayOutput {
	RealType command = RealType(0);
	RelayState state = RelayState::running;
};


// The relay autotuner. The measurement is the error, the setpoint minus the process output (the negative of the deviation from the
// operating point), so the relay's input is the error. The relay starts high, which drives a positive plant's output up and the error
// down until the relay switches low. Fed the deviation instead, the loop is positive feedback and the run times out. A cycle is the time between two rising switches of the relay, and its amplitude is half the
// spread of the measurement over that time. The first Settle cycles are dropped, and the run is done when Cycles more are complete.
//
// The ultimate gain is the describing function of the relay: |N(a)| = 4 d / (pi a) for any hysteresis below the amplitude a of the
// oscillation (Astrom and Murray, Feedback Systems, Chapter 10, Describing Functions, Example 10.12). The period is the mean of the
// measured cycles, in seconds: the mean in ticks over the FixedRate of the builder. The hysteresis moves the oscillation's frequency
// off the phase crossover, so the period is measured and not computed from the hysteresis.
//
// The checks of the configuration are made on the finished builder, and every message starts with "RelayTuner: ".
template<auto Make>
requires RelayTunerBuilderType<decltype(Make())>
class RelayTuner {
public:
	using Real = typename decltype(Make())::Real;


private:
	static constexpr decltype(Make()) config = Make();
	static constexpr bool hasRelay = config.HasRelay();
	static constexpr bool hasMeasure = config.HasMeasure();
	static constexpr bool hasTimeout = config.HasTimeout();
	static constexpr Real amplitudeLimit = config.AmplitudeValue();
	static constexpr Real hysteresisLimit = config.HysteresisValue();
	static constexpr Real biasLimit = config.BiasValue();
	static constexpr Real rateLimit = config.RateValue();
	static constexpr bool hasRate = config.HasRate();
	static constexpr bool relayFinite = IsFinite(amplitudeLimit) && IsFinite(hysteresisLimit) && IsFinite(biasLimit);

	static_assert(hasRelay, "RelayTuner: give a Relay");
	static_assert(hasMeasure, "RelayTuner: give a Measure");
	static_assert(hasTimeout, "RelayTuner: give a Timeout");
	static_assert(hasRate, "RelayTuner: give a FixedRate");
	static_assert(!config.RelayRepeated(), "RelayTuner: give Relay once");
	static_assert(!config.MeasureRepeated(), "RelayTuner: give Measure once");
	static_assert(!config.TimeoutRepeated(), "RelayTuner: give Timeout once");
	static_assert(!config.RateRepeated(), "RelayTuner: give FixedRate once");
	static_assert(!hasRate || (IsFinite(rateLimit) && rateLimit > Real(0)), "RelayTuner: the fixed rate must be positive");
	static_assert(!hasRelay || relayFinite, "RelayTuner: the relay values must be finite");
	static_assert(!hasRelay || hysteresisLimit >= Real(0), "RelayTuner: the hysteresis must not be negative");
	static_assert(!hasRelay || amplitudeLimit > hysteresisLimit, "RelayTuner: the relay amplitude must be above the hysteresis");
	static_assert(!hasMeasure || config.CyclesValue() >= 3, "RelayTuner: Measure needs at least three cycles");
	static_assert(!hasTimeout || config.TimeoutValue() > 0, "RelayTuner: the timeout must be at least one tick");

	static constexpr uint32 cyclesCount = config.CyclesValue();
	static constexpr uint32 settleCount = config.SettleValue();
	static constexpr uint32 timeoutTicks = config.TimeoutValue();

	RelayState state = RelayState::running;
	bool high = true;
	bool windowOpen = false;
	bool haveRise = false;
	uint32 ticks = 0;
	uint32 lastRiseTick = 0;
	uint32 completed = 0;
	uint32 counted = 0;
	uint32 sumPeriod = 0;
	uint32 minPeriod = 0;
	uint32 maxPeriod = 0;
	Real cycleMax = Real(0);
	Real cycleMin = Real(0);
	Real sumAmplitude = Real(0);
	Real minAmplitude = Real(0);
	Real maxAmplitude = Real(0);


public:
	constexpr RelayTuner() = default;


	// One step of the run, once per control tick, with the error (setpoint minus the process output). The command is the relay's output while
	// the run is running, and the bias once it has ended. A measurement that is not finite ends the run as aborted.
	RelayOutput<Real> Step(Real measurement) {
		if (state != RelayState::running) {
			return Finished();
		}

		if (!IsFinite(measurement)) {
			state = RelayState::aborted;
			return Finished();
		}

		ticks = ticks + 1;
		if (!windowOpen) {
			cycleMax = measurement;
			cycleMin = measurement;
			windowOpen = true;
		} else {
			if (measurement > cycleMax) {
				cycleMax = measurement;
			}
			if (measurement < cycleMin) {
				cycleMin = measurement;
			}
		}

		if (high && measurement < -hysteresisLimit) {
			high = false;
		} else if (!high && measurement > hysteresisLimit) {
			high = true;
			if (haveRise) {
				CompleteCycle((cycleMax - cycleMin) / Real(2));
			}
			haveRise = true;
			lastRiseTick = ticks;
			cycleMax = measurement;
			cycleMin = measurement;
		}

		if (state == RelayState::running && ticks >= timeoutTicks) {
			state = RelayState::timeout;
		}

		if (state != RelayState::running) {
			return Finished();
		}

		const Real command = high ? biasLimit + amplitudeLimit : biasLimit - amplitudeLimit;
		return RelayOutput<Real>{command, state};
	}


	// Ends the run now as aborted. The command goes to the bias from the next step on.
	void Abort() {
		if (state == RelayState::running) {
			state = RelayState::aborted;
		}
	}


	RelayState State() const {
		return state;
	}


	// The ultimate point of the averaged cycles, with the period in seconds. Call it once State() is done. A done run has its counted
	// cycles, whatever their spread: the run does not test convergence, so Quality is the caller's check that the cycles are steady.
	Ultimate<Real> Result() const {
		SystemAssert(state == RelayState::done);

		const Real cycles = static_cast<Real>(counted);
		const Real meanAmplitude = sumAmplitude / cycles;
		const Real meanPeriod = static_cast<Real>(sumPeriod) / cycles;

		Ultimate<Real> result;
		result.gain = (Real(4) / std::numbers::pi_v<Real>) * (amplitudeLimit / meanAmplitude);
		result.period = meanPeriod / rateLimit;

		const Real periodSpread = static_cast<Real>(maxPeriod - minPeriod) / meanPeriod;
		const Real amplitudeSpread = (maxAmplitude - minAmplitude) / meanAmplitude;
		result.quality = periodSpread > amplitudeSpread ? periodSpread : amplitudeSpread;
		return result;
	}


private:
	RelayOutput<Real> Finished() const {
		return RelayOutput<Real>{biasLimit, state};
	}


	// Completes the cycle that the rising switch closes. The cycle window holds the measurement of this tick.
	void CompleteCycle(Real amplitudeOfCycle) {
		completed = completed + 1;
		if (completed <= settleCount) {
			return;
		}

		const uint32 period = ticks - lastRiseTick;
		if (counted == 0) {
			minPeriod = period;
			maxPeriod = period;
			minAmplitude = amplitudeOfCycle;
			maxAmplitude = amplitudeOfCycle;
		} else {
			if (period < minPeriod) {
				minPeriod = period;
			}
			if (period > maxPeriod) {
				maxPeriod = period;
			}
			if (amplitudeOfCycle < minAmplitude) {
				minAmplitude = amplitudeOfCycle;
			}
			if (amplitudeOfCycle > maxAmplitude) {
				maxAmplitude = amplitudeOfCycle;
			}
		}

		counted = counted + 1;
		sumPeriod = sumPeriod + period;
		sumAmplitude = sumAmplitude + amplitudeOfCycle;
		if (counted == cyclesCount) {
			state = RelayState::done;
		}
	}
};


}
