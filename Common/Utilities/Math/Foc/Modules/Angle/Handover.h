#pragma once
#include <Utilities/CompileTime/Require.h>
#include <Utilities/Math/Foc/LoopBuilder.h>
#include <Utilities/Math/Foc/LoopState.h>
#include <Utilities/Math/Foc/MeasuredAngle.h>
#include <Utilities/Math/Foc/SpeedMeasure.h>
#include <Utilities/Math/Foc/Modules/Angle/AbsoluteSensor.h>
#include <Utilities/Math/Foc/Modules/Angle/OpenLoop.h>
#include <Utilities/Math/Foc/Modules/Angle/ResolverAngle.h>
#include <Utilities/Math/Foc/Modules/Angle/SensorlessSmo.h>
#include <Utilities/Math/Foc/Modules/Torque/CurrentLoop.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/NumberRange.h>
#include <Utilities/Math/Pid/Controller.h>
#include <Utilities/Result/ResultStatus.h>
#include <type_traits>


// Handover between two angle sources: a start source (OpenLoop) drives the rotor from rest, and a run source (AbsoluteSensor,
// ResolverAngle or SensorlessSmo) takes over once its angle is trusted. The loop's angle, state.theta, is the joined angle.
//
// Procedure. StartHandover(turnsPerSecond) starts it from its first tick; the sign of the argument is the direction, and its magnitude
// is not used (the ramp goes to the configured handover speed). Each phase is one tick of the loop.
// - starting: the current references are held (id zero, iq the start current with the direction's sign; the user's references are kept
//   and restored at the join). The open loop's frequency ramps at the configured acceleration up to the handover speed. The speed of
//   each source is measured over the configured window (SpeedMeasure). The rule holds when the start speed is at least the handover
//   speed, the run speed is within the tolerance of the start speed, and the run source is ready (SensorlessSmo's IsConverged; the
//   other run sources are always ready), for agreeTicks consecutive ticks. The angles are not required to agree: in an open-loop start
//   the rotor lags the open-loop angle by its load angle. If the rule has not held within timeoutTicks of StartHandover, the loop stops
//   and the state is failed.
// - joining: at the first joining tick the offset is the start angle minus the run angle, wrapped to half a turn. The joined angle is the
//   run angle plus the offset times the remaining fraction of joinTicks, so it falls linearly to the run angle. The user's id reference
//   is restored at the first joining tick. With a SpeedLoop the iq stays at the held value until the first speed period ends after the
//   join starts; the speed PI is then run once with its tracking on, so its output is the held iq, and the speed loop takes over.
//   Without a SpeedLoop the user's iq is restored at the join.
// - running: the joined angle is the run source's angle.
//
// MeasuredAngle. From the first joining tick on, the speed and the decoupling differentiate the run angle plus the offset of that tick,
// which equals the start angle there, so every difference is continuous at the switch and the offset ramp of the joined angle enters
// no speed. The offset is held until Reset or Restart. Before the join, MeasuredAngle is the joined angle, the start angle.
//
// The start source and the run source each write their angle to their own field (AngleField) when the loop has a handover; the
// handover reads the two fields and writes state.theta. The angle sources do not write state.theta.
//
// Idle: after the build, Reset and Start the procedure is idle, with the references held at zero and the joined angle the start
// source's; StartHandover starts it from idle or failed, and is refused with busy in the other phases. Halt (a stopped loop, or a
// non-finite tick) clears the rule's count and both speed windows: the phase, the join and the offset are kept.
namespace Foc {


// The phase of the handover, read by HandoverState().
enum class HandoverPhase {
	idle,
	starting,
	joining,
	running,
	failed
};


// The build-time values of the handover, in SI units: electrical turns and seconds. Each value is range-checked by the builder, and the
// ones that depend on the sample rate are checked by the loop's rules.
struct HandoverConfig {
	double startCurrent = 0.0;    // per unit of the loop's current, in (0, 1]: the iq the start holds
	double acceleration = 0.0;    // electrical turns per second squared, positive: the ramp of the open loop's frequency
	double handoverSpeed = 0.0;   // electrical turns per second, positive: the start speed at which the join may begin
	double speedTolerance = 0.0;  // electrical turns per second, positive: how far the run speed may be from the start speed
	uint32 measureRatio = 1;      // ticks in one speed window, at least 1
	uint32 agreeTicks = 1;        // consecutive ticks the rule must hold, at least 1
	uint32 joinTicks = 1;         // ticks of the join, at least 1
	uint32 timeoutTicks = 1;      // ticks the rule may take from StartHandover, at least agreeTicks
};


// The margin below the handover speed that the start speed's threshold allows, in turns per speed window. The start speed is the sum of
// the open loop's angle steps over a window. Each step is the increment, rounded to 2^-32 turn per tick (at most half a unit each, so
// ratio 2^-33 in all), and the sum telescopes to the difference of two angles, each rounded to the grid of the number type (a quantum q
// each, so 2q). A ramp at the handover speed reads up to this margin below it, so the threshold is the handover speed less the margin.
// The quantum is 2^-Q for an IQ, 2^-24 for a float (the grid of an angle below one turn) and zero for a double.
template<RealType T>
constexpr SetupReal<T> StartMargin(uint32 measureRatio) {
	using R = SetupReal<T>;
	R quantum = R(0);
	if constexpr (IQType<T>) {
		quantum = R(1) / static_cast<R>(T::one);
	} else if constexpr (std::is_same_v<T, float>) {
		quantum = R(5.9604644775390625e-8);
	}
	return R(2) * quantum + static_cast<R>(measureRatio) * R(1.1641532182693481e-10);
}


// The rounding of the stored threshold, in turns per window, taken below the margin: half a grid step of the number type (the final
// rounding of an IQ, half an ulp of a float at 0.02), and the setup's rounding of the subtraction at 0.02, two half ulps of a float
// (2^-29). A double is exact in its setup, so it has no rounding but the one of its own grid, which is none.
template<RealType T>
constexpr SetupReal<T> ThresholdRounding() {
	using R = SetupReal<T>;
	if constexpr (IQType<T>) {
		return R(1) / (R(2) * static_cast<R>(T::one)) + R(1.862645149230957e-9);
	} else if constexpr (std::is_same_v<T, float>) {
		return R(9.313225746154785e-10) + R(1.862645149230957e-9);
	} else {
		return R(0);
	}
}


namespace Tag {


struct Handover;
struct SpeedLoop;


}


// The builder method of the handover.
template<typename Self>
struct HandoverApi;


// The run-time methods: StartHandover and HandoverState.
template<typename Self, typename T>
struct HandoverRuntime;


namespace Tag {


struct Handover : ModuleTag<Role::angleJoin, Handover> {
	// The build-time values, per the number type: the start current, the acceleration and the handover speed and tolerance (per second),
	// and the ticks.
	template<RealType T>
	struct Config {
		T startCurrent = T(0);
		SetupReal<T> acceleration = SetupReal<T>(0);
		SetupReal<T> handoverSpeed = SetupReal<T>(0);
		SetupReal<T> speedTolerance = SetupReal<T>(0);
		uint32 measureRatio = 1;
		uint32 agreeTicks = 1;
		uint32 joinTicks = 1;
		uint32 timeoutTicks = 1;
	};


	// The run-time values: the phase, the holds, the ramp, the join, the speed windows of the two sources, and the user's references
	// that the procedure holds.
	template<RealType T, typename Chain>
	struct Data {
		HandoverPhase phase = HandoverPhase::idle;
		bool started = false;     // StartHandover has been called since the last Reset or Restart
		bool reversed = false;    // the direction: the start runs with a negative frequency
		bool holdId = false;      // the id reference is held at zero
		bool holdIq = false;      // the iq reference is held at the start current (also while the speed loop holds it)
		bool measuring = false;   // MeasuredAngle reads the measured angle of the join
		SetupReal<T> frequency = SetupReal<T>(0);   // the open loop's frequency, signed, turns per tick
		SetupReal<T> rampStep = SetupReal<T>(0);    // acceleration over the square of the sample rate, turns per tick
		SetupReal<T> rampLimit = SetupReal<T>(0);   // handover speed over the sample rate, turns per tick
		T startCurrent = T(0);
		T heldCurrent = T(0);     // the iq the procedure holds, with the direction's sign
		T startThreshold = T(0);  // handover speed over one speed window, turns per window
		T tolerance = T(0);       // speed tolerance over one speed window, turns per window
		T savedId = T(0);         // the user's id reference, kept while the procedure holds it
		T savedIq = T(0);         // the user's iq reference
		T offset = T(0);          // start angle minus run angle at the first joining tick, wrapped to half a turn
		T measured = T(0);        // the run angle plus the offset, in turns
		uint32 elapsed = 0;       // ticks since StartHandover
		uint32 agreed = 0;        // consecutive ticks in which the rule held
		uint32 joined = 0;        // ticks of the join so far
		SpeedMeasure<T> startMeasure;
		SpeedMeasure<T> runMeasure;


		// The procedure from its first tick: the starting phase, both holds, the ramp and the counters from zero.
		void Arm() {
			phase = HandoverPhase::starting;
			holdId = true;
			holdIq = true;
			measuring = false;
			frequency = SetupReal<T>(0);
			heldCurrent = reversed ? -startCurrent : startCurrent;
			elapsed = 0;
			agreed = 0;
			joined = 0;
			offset = T(0);
			measured = T(0);
		}


		// The idle procedure: not started, with the current references held at zero, so the loop makes no torque, and the joined angle is
		// the start source's. The saved references of the user are kept (Reset clears them).
		constexpr void Idle() {
			phase = HandoverPhase::idle;
			started = false;
			reversed = false;
			holdId = true;
			holdIq = true;
			measuring = false;
			frequency = SetupReal<T>(0);
			heldCurrent = T(0);
			offset = T(0);
			measured = T(0);
			elapsed = 0;
			agreed = 0;
			joined = 0;
			startMeasure.Reset();
			runMeasure.Reset();
		}
	};


	template<typename Self>
	using Builder = HandoverApi<Self>;


	template<typename Self, typename T>
	using Runtime = HandoverRuntime<Self, T>;


	// The rules that need the chain: the current loop, a positional speed PI with Integral and Tracking when there is a SpeedLoop, no
	// Alignment, and the sample-rate bounds of the handover speed, the window and the acceleration.
	template<typename Chain>
	static constexpr void Validate(const Chain& chain) {
		using T = typename Chain::ValueType;
		Require<"FOC: Handover needs CurrentLoop">(Chain::template Has<CurrentLoop>);
		Require<"FOC: Alignment and Handover are two start procedures: use one">(!Chain::template Has<Tag::Alignment>);
		if constexpr (Chain::template Has<Tag::SpeedLoop>) {
			using PidController = typename Chain::template Found<Tag::SpeedLoop>::Controller;
			Require<"FOC: Handover needs a positional speed PI with Integral and Tracking">(
				PidController::template Has<Pid::Tag::Integral> && PidController::template Has<Pid::Tag::Tracking> && !PidController::template Has<Pid::Tag::Velocity>);
		}
		if constexpr (Chain::template Has<Tag::OpenLoop>) {
			const Config<T>& config = chain;
			const Tag::OpenLoop::Config<T>& open = chain;
			double rate = static_cast<double>(open.sampleRate);
			double handover = static_cast<double>(config.handoverSpeed);
			Require<"FOC: Handover speed must be below half a turn per tick">(handover < 0.5 * rate);
			Require<"FOC: Handover speed window is beyond the range of the number type">(
				handover * static_cast<double>(config.measureRatio) / rate <= NumberRange<T>::maxAbs);
			Require<"FOC: Handover speed is below the quantization margin of its speed window">(
				handover * static_cast<double>(config.measureRatio) / rate > static_cast<double>(StartMargin<T>(config.measureRatio)));
			Require<"FOC: Handover speed tolerance window is beyond the range of the number type">(
				static_cast<double>(config.speedTolerance) * static_cast<double>(config.measureRatio) / rate <= NumberRange<T>::maxAbs);
			Require<"FOC: Handover acceleration per tick is beyond the range of the number type">(
				static_cast<double>(config.acceleration) / (rate * rate) <= NumberRange<T>::maxAbs);
		}
	}


	// The derived values of the procedure, from the build-time values and the sample rate of the open loop.
	template<typename Chain, typename Bus>
	static constexpr void Init(const Chain& chain, Bus& bus) {
		using T = typename Chain::ValueType;
		using R = SetupReal<T>;
		const Config<T>& config = chain;
		const Tag::OpenLoop::Config<T>& open = chain;
		Data<T, Chain>& data = LoopAccess::template DataOf<Handover>(bus);
		R rate = static_cast<R>(open.sampleRate);
		data.Idle();
		data.startCurrent = config.startCurrent;
		data.rampLimit = config.handoverSpeed / rate;
		data.rampStep = config.acceleration / (rate * rate);
		// The threshold is stored below the margin by its own rounding, so the stored value is never above the margin.
		data.startThreshold = RealFrom<T>(config.handoverSpeed * static_cast<R>(config.measureRatio) / rate
			- StartMargin<T>(config.measureRatio) - ThresholdRounding<T>());
		data.tolerance = RealFrom<T>(config.speedTolerance * static_cast<R>(config.measureRatio) / rate);
	}


	// The angle of the run source of this tick, from its own field.
	template<typename Chain, typename Bus>
	static constexpr typename Chain::ValueType RunAngle(Bus& bus) {
		if constexpr (Chain::template Has<Tag::SensorlessSmo>) {
			return LoopAccess::template DataOf<Tag::SensorlessSmo>(bus).angle;
		} else if constexpr (Chain::template Has<Tag::AbsoluteSensor>) {
			return LoopAccess::template DataOf<Tag::AbsoluteSensor>(bus).angle;
		} else {
			return LoopAccess::template DataOf<Tag::ResolverAngle>(bus).angle;
		}
	}


	// True when the run source is ready: SensorlessSmo's back EMF has converged; the other run sources are always ready.
	template<typename Chain, typename Bus>
	static constexpr bool RunReady(Bus& bus) {
		if constexpr (Chain::template Has<Tag::SensorlessSmo>) {
			return LoopAccess::template DataOf<Tag::SensorlessSmo>(bus).estimator.IsConverged();
		} else {
			return true;
		}
	}


	// The holds of this tick: the id reference at zero, and the iq at the held current, while the procedure holds them.
	template<RealType T, typename DataType, typename Current>
	static constexpr void Hold(const DataType& data, Current& current) {
		if (data.holdId) {
			current.idReference = T(0);
		}
		if (data.holdIq) {
			current.iqReference = data.heldCurrent;
		}
	}


	// One tick: the ramp and the rule while starting, the blend while joining, the run angle while running, and the holds of the tick.
	template<typename Chain, typename Bus>
	static constexpr void Step(const Chain& chain, LoopState<typename Chain::ValueType>& state, Bus& bus) {
		using T = typename Chain::ValueType;
		const Config<T>& config = chain;
		Data<T, Chain>& data = LoopAccess::template DataOf<Handover>(bus);
		typename Chain::template Found<Tag::CurrentLoop>::template Data<T, Chain>& current =
			LoopAccess::template DataOf<typename Chain::template Found<Tag::CurrentLoop>>(bus);
		Tag::OpenLoop::Data<T, Chain>& open = LoopAccess::template DataOf<Tag::OpenLoop>(bus);
		const T start = open.angle;
		const T run = RunAngle<Chain>(bus);
		if (!data.started) {
			// Idle: the joined angle is the start source's, and the holds keep the references at zero.
			state.theta = start;
			Hold<T>(data, current);
			return;
		}
		if (data.phase == HandoverPhase::failed) {
			state.theta = start;
			return;
		}

		if (data.phase == HandoverPhase::starting) {
			// The ramp: the frequency moves toward the handover speed in the direction, by the acceleration each tick.
			SetupReal<T> limit = data.rampLimit;
			SetupReal<T> target = data.reversed ? -limit : limit;
			if (data.frequency < target) {
				data.frequency += data.rampStep;
				if (data.frequency > target) {
					data.frequency = target;
				}
			} else if (data.frequency > target) {
				data.frequency -= data.rampStep;
				if (data.frequency < target) {
					data.frequency = target;
				}
			}
			uint32 increment = 0;
			if (OpenLoopIncrement<T>(data.frequency, increment) == ResultStatus::ok) {
				open.increment = increment;
			}

			data.startMeasure.Measure(start, config.measureRatio);
			data.runMeasure.Measure(run, config.measureRatio);
			T directed = data.reversed ? -data.startMeasure.speed : data.startMeasure.speed;
			T difference = data.runMeasure.speed - data.startMeasure.speed;
			if (difference < T(0)) {
				difference = -difference;
			}
			bool held = directed >= data.startThreshold && difference <= data.tolerance && RunReady<Chain>(bus);
			data.elapsed++;
			data.agreed = held ? data.agreed + 1 : 0;

			if (data.agreed >= config.agreeTicks) {
				// The join starts at this tick: the offset is taken here, the id reference is restored, and the iq is restored when there
				// is no speed loop to take it over (with one, the speed loop's first period end does).
				data.offset = WrapTurns<T>(start - run);
				data.phase = HandoverPhase::joining;
				data.measuring = true;
				data.joined = 0;
				data.holdId = false;
				current.idReference = data.savedId;
				if constexpr (!Chain::template Has<Tag::SpeedLoop>) {
					data.holdIq = false;
					current.iqReference = data.savedIq;
				}
			} else if (data.elapsed >= config.timeoutTicks) {
				data.phase = HandoverPhase::failed;
				data.holdId = false;
				data.holdIq = false;
				data.measuring = false;
				current.idReference = data.savedId;
				current.iqReference = data.savedIq;
				state.running = false;
				state.theta = start;
				return;
			} else {
				state.theta = start;
				Hold<T>(data, current);
				return;
			}
		}

		if (data.phase == HandoverPhase::joining) {
			// The fraction of the offset that remains: one at the first joining tick, falling to zero over joinTicks.
			T fraction = RealFrom<T>(static_cast<SetupReal<T>>(config.joinTicks - data.joined) / static_cast<SetupReal<T>>(config.joinTicks));
			state.theta = Tag::AbsoluteSensor::Fraction<T>(run + RealProduct<T>(data.offset, fraction));
			data.joined++;
			if (data.joined >= config.joinTicks) {
				data.phase = HandoverPhase::running;
			}
		} else {
			state.theta = run;
		}
		data.measured = Tag::AbsoluteSensor::Fraction<T>(run + data.offset);
		Hold<T>(data, current);
	}


	// The procedure back to its build-time state. Its speed windows and the join are cleared.
	template<typename Bus>
	static constexpr void Reset(Bus& bus) {
		using T = typename Bus::ValueType;
		Data<T, typename Bus::Config>& data = LoopAccess::template DataOf<Handover>(bus);
		data.Idle();
		data.savedId = T(0);
		data.savedIq = T(0);
	}


	// Called when the loop starts again after Stop: the procedure is idle, with the references held at zero and no ramp, so a start
	// from rest is needed to run again. A start on a rotor that still turns is not built.
	template<typename Bus>
	static constexpr void Restart(Bus& bus) {
		using T = typename Bus::ValueType;
		Data<T, typename Bus::Config>& data = LoopAccess::template DataOf<Handover>(bus);
		Tag::OpenLoop::Data<T, typename Bus::Config>& open = LoopAccess::template DataOf<Tag::OpenLoop>(bus);
		data.Idle();
		open.increment = 0;
	}


	// A tick that does not step the loop clears the rule's count and both speed windows: after the gap the windows are primed again, so
	// no speed from before the gap can complete the rule.
	template<typename Bus>
	static constexpr void Halt(Bus& bus) {
		using T = typename Bus::ValueType;
		Data<T, typename Bus::Config>& data = LoopAccess::template DataOf<Handover>(bus);
		data.agreed = 0;
		data.startMeasure.Reset();
		data.runMeasure.Reset();
	}


	// Finite when both angle sources are: the start source and the run source of the loop.
	template<typename Bus>
	static constexpr bool Finite(Bus& bus) {
		using Config = typename Bus::Config;
		bool run = true;
		if constexpr (Config::template Has<Tag::AbsoluteSensor>) {
			run = Tag::AbsoluteSensor::Finite(bus);
		} else if constexpr (Config::template Has<Tag::ResolverAngle>) {
			run = Tag::ResolverAngle::Finite(bus);
		} else if constexpr (Config::template Has<Tag::SensorlessSmo>) {
			run = Tag::SensorlessSmo::Finite(bus);
		}
		return Tag::OpenLoop::Finite(bus) && run;
	}
};


}


// The builder method of the handover. The values are checked here against the range of the number type; the sample rate is checked by
// the loop's rules.
template<typename Self>
struct HandoverApi {
	constexpr auto Handover(HandoverConfig config) const {
		using T = typename Self::ValueType;
		using R = SetupReal<T>;
		const Self& self = static_cast<const Self&>(*this);
		Require<"FOC: Handover needs a start current in (0, 1]">(config.startCurrent > 0.0 && config.startCurrent <= 1.0);
		Require<"FOC: Handover needs a positive acceleration">(config.acceleration > 0.0);
		Require<"FOC: Handover needs a positive handover speed">(config.handoverSpeed > 0.0);
		Require<"FOC: Handover needs a positive speed tolerance">(config.speedTolerance > 0.0);
		Require<"FOC: Handover needs at least one tick in a speed window">(config.measureRatio >= 1);
		Require<"FOC: a speed window is beyond the range of the number type">(static_cast<double>(config.measureRatio) * 0.5 <= NumberRange<T>::maxAbs);
		Require<"FOC: Handover needs at least one agreeing tick">(config.agreeTicks >= 1);
		Require<"FOC: Handover needs at least one join tick">(config.joinTicks >= 1);
		Require<"FOC: Handover's timeout must be at least agreeTicks">(config.timeoutTicks >= config.agreeTicks);
		if constexpr (Self::template Has<Tag::Handover>) {
			Require<"FOC: Handover is given twice">(false);
			return self;
		} else {
			typename Tag::Handover::template Config<T> value;
			value.startCurrent = RealFrom<T>(static_cast<R>(config.startCurrent));
			value.acceleration = static_cast<R>(config.acceleration);
			value.handoverSpeed = static_cast<R>(config.handoverSpeed);
			value.speedTolerance = static_cast<R>(config.speedTolerance);
			value.measureRatio = config.measureRatio;
			value.agreeTicks = config.agreeTicks;
			value.joinTicks = config.joinTicks;
			value.timeoutTicks = config.timeoutTicks;
			return self.template Add<Tag::Handover>(value);
		}
	}
};


// The run-time methods of the handover.
template<typename Self, typename T>
struct HandoverRuntime {
	// Starts the procedure from its first tick, in the direction of the sign of turnsPerSecond (its magnitude is not used). NaN and zero are
	// invalidParameter; a magnitude of half a turn per tick or more is outOfRange. A refused call keeps the previous state.
	ResultStatus StartHandover(T turnsPerSecond) {
		using R = SetupReal<T>;
		Self& self = static_cast<Self&>(*this);
		// A stopped loop takes no start: the procedure would be idled at the loop's next Start (Restart), and the request lost.
		if (!LoopAccess::State(self).running) {
			return ResultStatus::notReady;
		}
		// A procedure in progress is not restarted: the rotor is running under it, and a start from rest is only accepted from idle or failed.
		const HandoverPhase phase = HandoverState();
		if (phase == HandoverPhase::starting || phase == HandoverPhase::joining || phase == HandoverPhase::running) {
			return ResultStatus::busy;
		}
		R value = static_cast<R>(turnsPerSecond);
		if (value - value != R(0) || value == R(0)) {
			return ResultStatus::invalidParameter;
		}
		Tag::OpenLoop::Data<T, typename Self::Config>& open = LoopAccess::template DataOf<Tag::OpenLoop>(self);
		R perTick = value / static_cast<R>(open.sampleRate);
		R magnitude = perTick < R(0) ? -perTick : perTick;
		if (magnitude >= R(0.5)) {
			return ResultStatus::outOfRange;
		}
		Tag::Handover::Data<T, typename Self::Config>& data = LoopAccess::template DataOf<Tag::Handover>(self);
		data.reversed = value < R(0);
		data.started = true;
		data.Arm();
		data.startMeasure.Restart();
		data.runMeasure.Restart();
		return ResultStatus::ok;
	}


	// The phase of the procedure: starting, joining, running, or failed.
	HandoverPhase HandoverState() const {
		const Self& self = static_cast<const Self&>(*this);
		return LoopAccess::template ConstDataOf<Tag::Handover>(self).phase;
	}
};


// The joined-angle hook of CurrentLoop: the id and iq the user sets are saved, and written to the loop unless the procedure holds them.
template<typename Chain, typename Bus, typename T>
void HandoverSetReference(Bus& bus, T id, T iq) {
	typename Tag::Handover::template Data<T, Chain>& data = LoopAccess::template DataOf<Tag::Handover>(bus);
	data.savedId = id;
	data.savedIq = iq;
	typename Chain::template Found<Tag::CurrentLoop>::template Data<T, Chain>& current =
		LoopAccess::template DataOf<typename Chain::template Found<Tag::CurrentLoop>>(bus);
	if (!data.holdId) {
		current.idReference = id;
	}
	if (!data.holdIq) {
		current.iqReference = iq;
	}
}


}
