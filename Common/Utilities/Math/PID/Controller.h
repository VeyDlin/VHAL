#pragma once
#include <Utilities/Callback/Delegate.h>
#include <Utilities/Math/FOC/RampController.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/MathUtilities.h>
#include <Utilities/Math/PID/Builder.h>
#include <Utilities/Math/PID/GainTable.h>
#include <algorithm>
#include <cstddef>


// A PID controller whose modules are chosen by its configuration (PID::Builder). Controller<Make> takes a function that returns the
// builder: Controller<+[] { return PID::Builder<float>().Proportional(1.0f).Integral(2.0f).FixedRate(1000); }>. A module that is not
// in the builder has no code, no field and no setter.
//
// Equations: Astrom and Hagglund, PID Controllers: Theory, Design and Tuning, 2nd ed., ISA 1995 (the set-point weighting, the
// integral, the filtered derivative and the anti-windup sections). The discrete forms are in the wiki page Common/Utilities/Math/PID.
namespace PID {


// The state of one module. A module that is not in the builder has an empty Part, so it takes no space in the controller.
template<typename Module, bool On, typename Payload>
struct Part {
	Payload value{};
};


template<typename Module, typename Payload>
struct Part<Module, false, Payload> {
};


// Empty state of a module that has no run-time value.
struct NoState {
};


// The derivative filter: a first-order low-pass of the scaled error, y = gain x + feedback y1, with gain = p/(1+p) and
// feedback = 1/(1+p), p = N Ts. The coefficients are set up in the real type of the setup, so no time constant is formed in Type.
template<typename Type>
struct FilterState {
	Type gain = Type(0);
	Type feedback = Type(0);
	Type output = Type(0);
};


template<typename Type>
struct Range {
	Type minimum = Type(0);
	Type maximum = Type(0);
};


template<typename Type>
struct TrackState {
	bool active = false;
	Type value = Type(0);
};


template<typename Type>
struct RateState {
	uint32 frequency = 0;
	Type time = Type(1);
};


struct FreezeState {
	bool frozen = false;
};


template<typename Type>
struct VelocityState {
	Type previous = Type(0);
	Type beforePrevious = Type(0);
};


// The band and the hold of an event. The hold is kept as a count of samples: holdSamples is the smallest count whose time reaches the
// hold time, and count is the number of steps the condition has held.
template<typename Type, typename Owner>
struct EventState {
	Callback::Delegate<void(Owner&)> handler;
	Type minimum = Type(0);
	Type maximum = Type(0);
	Type seconds = Type(0);
	uint32 holdSamples = 0;
	uint32 count = 0;
	bool fired = false;
};


// The column of a gain in a table row.
enum class GainColumn {
	Proportional,
	Integral,
	Derivative
};


// The gain of one row in a column.
template<typename Type, std::size_t Rows>
Type PickGain(const typename Table<Type, Rows>::Row& row, GainColumn column) {
	if (column == GainColumn::Proportional) {
		return row.proportional;
	}
	if (column == GainColumn::Integral) {
		return row.integral;
	}
	return row.derivative;
}


// The gain of a column at the schedule value x, from a table of rows that rise in x.
template<typename Type, std::size_t Rows>
Type ScheduledGain(const Table<Type, Rows>& table, Type x, GainColumn column) {
	using Row = typename Table<Type, Rows>::Row;

	if (x <= table.rows[0].x) {
		return PickGain<Type, Rows>(table.rows[0], column);
	}
	if (x >= table.rows[Rows - 1].x) {
		return PickGain<Type, Rows>(table.rows[Rows - 1], column);
	}

	for (std::size_t index = 1; index < Rows; ++index) {
		if (x <= table.rows[index].x) {
			const Row& low = table.rows[index - 1];
			const Row& high = table.rows[index];
			return MathUtilities::Interpolation<Type>(low.x, PickGain<Type, Rows>(low, column), high.x,
				PickGain<Type, Rows>(high, column), x);
		}
	}

	return PickGain<Type, Rows>(table.rows[Rows - 1], column);
}


template<auto (*Make)()>
class Controller {
public:
	using Config = decltype(Make());
	using Type = typename Config::ValueType;
	using Handler = Callback::Delegate<void(Controller&)>;


	template<typename Module>
	static constexpr bool Has = Config::template Has<Module>;


	// A gain is a constant of its module only without a GainSchedule, which supplies the gains of all three terms.
	static constexpr bool constantProportional = Has<Tag::Proportional> && !Has<Tag::GainSchedule>;
	static constexpr bool constantIntegral = Has<Tag::Integral> && !Has<Tag::GainSchedule>;
	static constexpr bool constantDerivative = Has<Tag::Derivative> && !Has<Tag::GainSchedule>;


private:
	// The configured values, each read from the builder as a constant expression. A value becomes an immediate in the code or the
	// initial value of a field, and the builder object is not in the image. A value of a module that is not in the builder is never read.
	static constexpr Type configProportional = Make().settings.proportional;
	static constexpr Type configIntegral = Make().settings.integral;
	static constexpr Type configDerivative = Make().settings.derivative;
	static constexpr Type configFilterFrequency = Make().settings.filterFrequency;
	static constexpr Type configBackCalculation = Make().settings.backCalculation;
	static constexpr Type configOutputMin = Make().settings.outputMin;
	static constexpr Type configOutputMax = Make().settings.outputMax;
	static constexpr Type configRateLimit = Make().settings.rateLimit;
	static constexpr Type configIntegratorMin = Make().settings.integratorMin;
	static constexpr Type configIntegratorMax = Make().settings.integratorMax;
	static constexpr Type configSetpointProportional = Make().settings.setpointProportional;
	static constexpr Type configSetpointDerivative = Make().settings.setpointDerivative;
	static constexpr Type configCycleMin = Make().settings.cycleMin;
	static constexpr Type configCycleMax = Make().settings.cycleMax;
	static constexpr Type configZoneStart = Make().settings.zoneStart;
	static constexpr Type configZoneEnd = Make().settings.zoneEnd;
	static constexpr Type configSettledMin = Make().settings.settledMin;
	static constexpr Type configSettledMax = Make().settings.settledMax;
	static constexpr Type configSettledSeconds = Make().settings.settledSeconds;
	static constexpr Type configUnsettledMin = Make().settings.unsettledMin;
	static constexpr Type configUnsettledMax = Make().settings.unsettledMax;
	static constexpr Type configUnsettledSeconds = Make().settings.unsettledSeconds;
	static constexpr Type configFeedforward = Make().settings.feedforward;
	static constexpr Type configScheduleValue = Make().settings.scheduleValue;
	static constexpr uint32 configFrequency = Make().settings.frequency;
	static constexpr auto configSchedule = Make().schedule;
	static_assert(Make().Check(), "PID: the builder does not pass its rules");


	Type reference = Type(0);
	Type feedback = Type(0);
	Type output = Type(0);

	[[no_unique_address]] Part<Tag::Proportional, constantProportional, Type> proportional;
	[[no_unique_address]] Part<Tag::Integral, constantIntegral, Type> integralGain;
	[[no_unique_address]] Part<Tag::Integral, Has<Tag::Integral>, Type> integrator;
	[[no_unique_address]] Part<Tag::Derivative, constantDerivative, Type> derivativeGain;
	[[no_unique_address]] Part<Tag::Derivative, Has<Tag::Derivative>, Type> previousSource;
	[[no_unique_address]] Part<Tag::DerivativeFilter, Has<Tag::DerivativeFilter>, FilterState<Type>> derivativeFilter;
	[[no_unique_address]] Part<Tag::OutputLimits, Has<Tag::OutputLimits>, Range<Type>> outputLimits;
	[[no_unique_address]] Part<Tag::IntegratorLimits, Has<Tag::IntegratorLimits>, Range<Type>> integratorLimits;
	[[no_unique_address]] Part<Tag::Feedforward, Has<Tag::Feedforward>, Type> feedforward;
	[[no_unique_address]] Part<Tag::BackCalculation, Has<Tag::BackCalculation>, Type> backCalculation;
	[[no_unique_address]] Part<Tag::Tracking, Has<Tag::Tracking>, TrackState<Type>> tracking;
	[[no_unique_address]] Part<Tag::GainSchedule, Has<Tag::GainSchedule>, Type> scheduleValue;
	[[no_unique_address]] Part<Tag::VariableRate, Has<Tag::VariableRate>, RateState<Type>> rate;
	[[no_unique_address]] Part<Tag::Freezable, Has<Tag::Freezable>, FreezeState> freeze;
	[[no_unique_address]] Part<Tag::TrackError, Has<Tag::TrackError>, Type> trackError;
	[[no_unique_address]] Part<Tag::Velocity, Has<Tag::Velocity>, VelocityState<Type>> velocity;
	[[no_unique_address]] Part<Tag::Settled, Has<Tag::Settled>, EventState<Type, Controller>> settled;
	[[no_unique_address]] Part<Tag::Unsettled, Has<Tag::Unsettled>, EventState<Type, Controller>> unsettled;


public:
	Controller() {
		if constexpr (constantProportional) {
			proportional.value = configProportional;
		}
		if constexpr (constantIntegral) {
			integralGain.value = configIntegral;
		}
		if constexpr (constantDerivative) {
			derivativeGain.value = configDerivative;
		}
		if constexpr (Has<Tag::DerivativeFilter>) {
			SetFilterSampling(InitialSamplingTime());
		}
		if constexpr (Has<Tag::OutputLimits>) {
			outputLimits.value.minimum = configOutputMin;
			outputLimits.value.maximum = configOutputMax;
		}
		if constexpr (Has<Tag::IntegratorLimits>) {
			integratorLimits.value.minimum = configIntegratorMin;
			integratorLimits.value.maximum = configIntegratorMax;
		}
		if constexpr (Has<Tag::Feedforward>) {
			feedforward.value = configFeedforward;
		}
		if constexpr (Has<Tag::BackCalculation>) {
			backCalculation.value = configBackCalculation;
		}
		if constexpr (Has<Tag::GainSchedule>) {
			scheduleValue.value = configScheduleValue;
		}
		if constexpr (Has<Tag::VariableRate>) {
			rate.value.frequency = 0;
			rate.value.time = Type(1);
		}
		if constexpr (Has<Tag::Settled>) {
			settled.value.minimum = configSettledMin;
			settled.value.maximum = configSettledMax;
			settled.value.seconds = configSettledSeconds;
		}
		if constexpr (Has<Tag::Unsettled>) {
			unsettled.value.minimum = configUnsettledMin;
			unsettled.value.maximum = configUnsettledMax;
			unsettled.value.seconds = configUnsettledSeconds;
		}
		UpdateHolds();
	}


	// The sampling rate of a fixed-rate controller in hertz, and zero for a variable rate. A cascade checks its levels with it.
	static constexpr uint32 FixedRate() {
		return configFrequency;
	}


	// A controller on its own is one level of a cascade: level 0 is the controller itself.
	template<std::size_t Index>
	Controller& Level() {
		static_assert(Index == 0, "PID: a controller has one level");
		return *this;
	}


	// The reference is clamped by the dead zone at this call: a reference inside the zone is moved to its nearer edge (DeadZone) or
	// held at the edge of the zone it is on (DeadZoneClamped).
	Controller& SetReference(Type value) {
		reference = ClampDeadZone(value);
		return *this;
	}


	Controller& SetFeedback(Type value) {
		feedback = value;
		return *this;
	}


	// One step of the controller. A frozen controller and a variable rate of zero keep their output and state.
	Controller& Resolve() {
		if constexpr (Has<Tag::Freezable>) {
			if (freeze.value.frozen) {
				return *this;
			}
		}
		if constexpr (Has<Tag::VariableRate>) {
			if (rate.value.frequency == 0) {
				return *this;
			}
		}

		Type dt = SamplingTime();
		Type wrapped = WrappedError();
		Type error = Signed(wrapped);

		if constexpr (Has<Tag::Velocity>) {
			ResolveVelocity(error, dt);
		} else {
			ResolvePosition(wrapped, error, dt);
		}

		if constexpr (Has<Tag::TrackError>) {
			trackError.value = error;
		}

		ProcessEvents(error);
		return *this;
	}


	Type Get() const {
		return output;
	}


	Type GetLastError() const requires (Has<Tag::TrackError>) {
		return trackError.value;
	}


	// Clears the integrator, the derivative and filter state, the velocity history and the output. The events start again.
	Controller& Reset() {
		output = Type(0);
		if constexpr (Has<Tag::Integral>) {
			integrator.value = Type(0);
		}
		if constexpr (Has<Tag::Derivative>) {
			previousSource.value = Type(0);
		}
		if constexpr (Has<Tag::DerivativeFilter>) {
			derivativeFilter.value.output = Type(0);
		}
		if constexpr (Has<Tag::TrackError>) {
			trackError.value = Type(0);
		}
		if constexpr (Has<Tag::Velocity>) {
			velocity.value = VelocityState<Type>{};
		}
		if constexpr (Has<Tag::Settled>) {
			settled.value.count = 0;
			settled.value.fired = false;
		}
		if constexpr (Has<Tag::Unsettled>) {
			unsettled.value.count = 0;
			unsettled.value.fired = false;
		}
		return *this;
	}


	Controller& SetProportional(Type value) requires (Has<Tag::Proportional> && !Has<Tag::GainSchedule>) {
		proportional.value = value;
		return *this;
	}


	Controller& SetIntegral(Type value) requires (Has<Tag::Integral> && !Has<Tag::GainSchedule>) {
		integralGain.value = value;
		return *this;
	}


	Controller& SetDerivative(Type value) requires (Has<Tag::Derivative> && !Has<Tag::GainSchedule>) {
		derivativeGain.value = value;
		return *this;
	}


	Controller& SetOutputLimits(Type minimum, Type maximum) requires (Has<Tag::OutputLimits>) {
		outputLimits.value.minimum = minimum;
		outputLimits.value.maximum = maximum;
		return *this;
	}


	Controller& SetIntegratorLimits(Type minimum, Type maximum) requires (Has<Tag::IntegratorLimits>) {
		integratorLimits.value.minimum = minimum;
		integratorLimits.value.maximum = maximum;
		return *this;
	}


	Controller& SetFeedforward(Type value) requires (Has<Tag::Feedforward>) {
		feedforward.value = value;
		return *this;
	}


	// The back-calculation gain Kb. A gain outside 0 < Kb Ts < 2 at the current rate is refused: the call returns false and the old gain
	// stays. A variable rate of zero accepts any gain above zero, since the loop does not run.
	bool SetBackCalculation(Type gain) requires (Has<Tag::BackCalculation>) {
		if (!BackCalculationStable(gain)) {
			return false;
		}
		backCalculation.value = gain;
		return true;
	}


	// While tracking is on, the output is value and the integrator follows it, so the output does not step when tracking ends.
	Controller& SetTracking(bool active, Type value) requires (Has<Tag::Tracking>) {
		tracking.value.active = active;
		tracking.value.value = value;
		return *this;
	}


	Controller& SetScheduleValue(Type value) requires (Has<Tag::GainSchedule>) {
		scheduleValue.value = value;
		return *this;
	}


	// The sampling rate of a variable-rate loop. Zero stops the loop: Resolve keeps the output.
	Controller& SetSamplingFrequency(uint32 hertz) requires (Has<Tag::VariableRate>) {
		rate.value.frequency = hertz;
		if (hertz > 0) {
			rate.value.time = RealFrom<Type>(1.0f / static_cast<float>(hertz));
			if constexpr (Has<Tag::DerivativeFilter>) {
				SetFilterSampling(SetupReal<Type>(1) / static_cast<SetupReal<Type>>(hertz));
			}
		}
		UpdateHolds();
		return *this;
	}


	Controller& SetSettledHandler(Handler handler) requires (Has<Tag::Settled>) {
		settled.value.handler = handler;
		return *this;
	}


	// The band of the settled event and its hold time in seconds: the error inside [minimum, maximum] for seconds.
	Controller& SetSettledBand(Type minimum, Type maximum, Type seconds) requires (Has<Tag::Settled>) {
		settled.value.minimum = minimum;
		settled.value.maximum = maximum;
		settled.value.seconds = seconds;
		UpdateHolds();
		return *this;
	}


	Controller& SetUnsettledBand(Type minimum, Type maximum, Type seconds) requires (Has<Tag::Unsettled>) {
		unsettled.value.minimum = minimum;
		unsettled.value.maximum = maximum;
		unsettled.value.seconds = seconds;
		UpdateHolds();
		return *this;
	}


	Controller& SetUnsettledHandler(Handler handler) requires (Has<Tag::Unsettled>) {
		unsettled.value.handler = handler;
		return *this;
	}


	Controller& SetFrozen(bool frozen) requires (Has<Tag::Freezable>) {
		freeze.value.frozen = frozen;
		return *this;
	}


private:
	// True when the back-calculation gain keeps the integrator stable at the current rate: 0 < Kb Ts < 2, with Ts = 1 / rate.
	bool BackCalculationStable(Type gain) const {
		if (!(gain > Type(0))) {
			return false;
		}
		if (CurrentHertz() == 0) {
			return true;
		}
		using Real = SetupReal<Type>;
		return static_cast<Real>(gain) < Real(2) * static_cast<Real>(CurrentHertz());
	}


	// The sampling time of the loop: a constant for a fixed rate, the stored value for a variable one.
	Type SamplingTime() const {
		if constexpr (Has<Tag::VariableRate>) {
			return rate.value.time;
		} else {
			return RealFrom<Type>(1.0f / static_cast<float>(configFrequency));
		}
	}


	// A variable-rate filter is built with a time of one until the first rate is set; the rate of zero skips every step anyway.
	static SetupReal<Type> InitialSamplingTime() {
		if constexpr (Has<Tag::VariableRate>) {
			return SetupReal<Type>(1);
		} else {
			return SetupReal<Type>(1) / static_cast<SetupReal<Type>>(configFrequency);
		}
	}


	// The coefficients of the derivative filter at a sampling time, p = N Ts: gain = p/(1+p) and feedback = 1/(1+p), set up in the real
	// type. The filter state is kept.
	void SetFilterSampling(SetupReal<Type> samplingTime) {
		if constexpr (Has<Tag::DerivativeFilter>) {
			using Real = SetupReal<Type>;
			Real p = static_cast<Real>(configFilterFrequency) * samplingTime;
			Real denominator = Real(1) + p;
			derivativeFilter.value.gain = RealFrom<Type>(p / denominator);
			derivativeFilter.value.feedback = RealFrom<Type>(Real(1) / denominator);
		}
	}


	// The error with the sign of the controller: feedback minus reference for an inverted plant, reference minus feedback otherwise.
	Type Signed(Type value) const {
		if constexpr (Has<Tag::Inverted>) {
			return -value;
		} else {
			return value;
		}
	}


	// The reference minus the feedback, wrapped into half a cycle on either side for a cyclic input. A dead zone changes the path that
	// the error takes around the zone. The clamped form of a dead zone does not wrap the error.
	Type WrappedError() const {
		Type error = reference - feedback;

		if constexpr (!Has<Tag::CyclicInput> || Has<Tag::DeadZoneClamped>) {
			return error;
		} else {
			using std::min;
			using std::max;

			Type full = FullCycle();
			Type half = full / Type(2);

			if (error > half) {
				error -= full;
			} else if (error < -half) {
				error += full;
			}

			if constexpr (Has<Tag::DeadZone>) {
				if (feedback >= configZoneStart && feedback <= configZoneEnd) {
					return error;
				}

				Type endFeedback = error + feedback;
				Type pathStart = min(endFeedback, feedback);
				Type pathEnd = max(endFeedback, feedback);

				Type deadStart = configZoneStart;
				Type deadEnd = configZoneEnd;

				// The path can leave the cyclic range on either side; the zone repeats one cycle further out on that side.
				if (pathEnd > configCycleMax) {
					deadStart += full;
					deadEnd += full;
				} else if (pathStart < configCycleMin) {
					deadStart -= full;
					deadEnd -= full;
				}

				if (deadStart < pathEnd && deadEnd > pathStart) {
					if (error < Type(0)) {
						error += full;
					} else {
						error -= full;
					}
				}
			}

			return error;
		}
	}


	// The change of an angle-like signal between two steps, wrapped into half a cycle.
	Type WrapChange(Type change) const {
		Type full = FullCycle();
		Type half = full / Type(2);
		if (change > half) {
			return change - full;
		}
		if (change < -half) {
			return change + full;
		}
		return change;
	}


	static Type FullCycle() {
		return configCycleMax - configCycleMin;
	}


	Type ClampDeadZone(Type value) const {
		if constexpr (Has<Tag::DeadZone>) {
			if (value >= configZoneStart && value <= configZoneEnd) {
				using std::abs;
				if (abs(configZoneStart - value) > abs(configZoneEnd - value)) {
					return configZoneEnd;
				}
				return configZoneStart;
			}
		} else if constexpr (Has<Tag::DeadZoneClamped>) {
			if (value >= configCycleMin && value <= configZoneStart) {
				return configZoneStart;
			}
			if (value >= configZoneEnd && value <= configCycleMax) {
				return configZoneEnd;
			}
		}
		return value;
	}


	static Type Clamp(Type value, Type minimum, Type maximum) {
		return std::clamp(value, minimum, maximum);
	}


	// The gains: the constant of the module, or the value of the schedule at the schedule value.
	Type ProportionalGain() const {
		if constexpr (Has<Tag::GainSchedule>) {
			return ScheduledGain(configSchedule, scheduleValue.value, GainColumn::Proportional);
		} else {
			return proportional.value;
		}
	}


	Type IntegralGain() const {
		if constexpr (Has<Tag::GainSchedule>) {
			return ScheduledGain(configSchedule, scheduleValue.value, GainColumn::Integral);
		} else {
			return integralGain.value;
		}
	}


	Type DerivativeGain() const {
		if constexpr (Has<Tag::GainSchedule>) {
			return ScheduledGain(configSchedule, scheduleValue.value, GainColumn::Derivative);
		} else {
			return derivativeGain.value;
		}
	}


	// The output of the output limits, or the value itself without them.
	Type Saturate(Type value) const {
		if constexpr (Has<Tag::OutputLimits>) {
			return Clamp(value, outputLimits.value.minimum, outputLimits.value.maximum);
		} else {
			return value;
		}
	}


	// The derivative term of this step. The source is the error (with the set-point weight c), or the measurement with its sign
	// reversed for DerivativeOnMeasurement. Without a filter the term is Kd times the difference over the sampling time. With a
	// filter it is the first-order low-pass of that term, corner N (1/s), in backward Euler: p/(1+p) times the term plus 1/(1+p) times
	// the previous output, p = N Ts. The change is wrapped before it is filtered, so a cyclic filtered derivative is the filter of the
	// unwrapped signal.
	Type DerivativeTerm(Type wrapped, Type error, Type dt) {
		if constexpr (!Has<Tag::Derivative>) {
			return Type(0);
		} else {
			Type source = error;
			if constexpr (Has<Tag::DerivativeOnMeasurement>) {
				source = Signed(Type(0) - feedback);
			} else if constexpr (Has<Tag::SetpointWeights>) {
				source = Signed(wrapped - (Type(1) - configSetpointDerivative) * reference);
			}

			Type gain = DerivativeGain();

			Type change = source - previousSource.value;
			previousSource.value = source;
			if constexpr (Has<Tag::CyclicInput>) {
				change = WrapChange(change);
			}
			Type rate = gain * change / dt;

			if constexpr (Has<Tag::DerivativeFilter>) {
				Type filtered = derivativeFilter.value.gain * rate + derivativeFilter.value.feedback * derivativeFilter.value.output;
				derivativeFilter.value.output = filtered;
				return filtered;
			} else {
				return rate;
			}
		}
	}


	// The position form: u = P + I + D + ff, saturated and rate-limited. The integrator is updated with the anti-windup of the builder.
	void ResolvePosition(Type wrapped, Type error, Type dt) {
		Type base = Type(0);

		if constexpr (Has<Tag::Proportional>) {
			Type proportionalError = error;
			if constexpr (Has<Tag::SetpointWeights>) {
				proportionalError = Signed(wrapped - (Type(1) - configSetpointProportional) * reference);
			}
			base = ProportionalGain() * proportionalError;
		}

		base += DerivativeTerm(wrapped, error, dt);

		if constexpr (Has<Tag::Feedforward>) {
			base += feedforward.value;
		}

		if constexpr (Has<Tag::Tracking>) {
			if (tracking.value.active) {
				output = tracking.value.value;
				if constexpr (Has<Tag::Integral>) {
					integrator.value = tracking.value.value - base;
				}
				return;
			}
		}

		Type next = base;
		if constexpr (Has<Tag::Integral>) {
			Type gain = IntegralGain();
			Type previous = integrator.value;
			Type candidate = previous + (gain * error) * dt;

			if constexpr (Has<Tag::ConditionalIntegration>) {
				Type unsaturated = base + previous;
				bool aboveMaximum = unsaturated > outputLimits.value.maximum && error > Type(0);
				bool belowMinimum = unsaturated < outputLimits.value.minimum && error < Type(0);
				if (aboveMaximum || belowMinimum) {
					candidate = previous;
				}
			}

			if constexpr (Has<Tag::IntegratorLimits>) {
				candidate = Clamp(candidate, integratorLimits.value.minimum, integratorLimits.value.maximum);
			}

			if constexpr (Has<Tag::BackCalculation>) {
				Type unsaturated = base + candidate;
				Type excess = Saturate(unsaturated) - unsaturated;
				candidate += (backCalculation.value * excess) * dt;
				if constexpr (Has<Tag::IntegratorLimits>) {
					candidate = Clamp(candidate, integratorLimits.value.minimum, integratorLimits.value.maximum);
				}
			}

			integrator.value = candidate;
			next = base + candidate;
		}

		next = Saturate(next);

		if constexpr (Has<Tag::OutputRateLimit>) {
			next = RampController<Type>::Ramper(next, output, configRateLimit * dt);
		}

		output = next;
	}


	// The velocity form: u(k) = u(k-1) + Kp (e - e1) + Ki dt e + Kd (e - 2 e1 + e2) / dt, saturated and rate-limited.
	void ResolveVelocity(Type error, Type dt) {
		Type change = Type(0);

		if constexpr (Has<Tag::Proportional>) {
			change += ProportionalGain() * (error - velocity.value.previous);
		}
		if constexpr (Has<Tag::Integral>) {
			change += (IntegralGain() * error) * dt;
		}
		if constexpr (Has<Tag::Derivative>) {
			Type second = error - Type(2) * velocity.value.previous + velocity.value.beforePrevious;
			change += DerivativeGain() * second / dt;
		}

		Type next = Saturate(output + change);

		if constexpr (Has<Tag::OutputRateLimit>) {
			next = RampController<Type>::Ramper(next, output, configRateLimit * dt);
		}

		output = next;
		velocity.value.beforePrevious = velocity.value.previous;
		velocity.value.previous = error;
	}


	// Settled: the error inside the band for the hold time fires once, and the event is armed again when the error leaves the band.
	// Unsettled: the error outside the band for the hold time fires once.
	void ProcessEvents(Type error) {
		if constexpr (Has<Tag::Settled>) {
			bool inside = error >= settled.value.minimum && error <= settled.value.maximum;
			ProcessEvent(settled.value, inside);
		}

		if constexpr (Has<Tag::Unsettled>) {
			bool outside = error >= unsettled.value.maximum || error <= unsettled.value.minimum;
			ProcessEvent(unsettled.value, outside);
		}
	}


	// One step of an event: a condition that holds for holdSamples steps runs the handler once. The condition going false arms it again.
	void ProcessEvent(EventState<Type, Controller>& event, bool holds) {
		if (!holds) {
			event.count = 0;
			event.fired = false;
			return;
		}
		if (event.fired) {
			return;
		}
		event.count++;
		if (event.count >= event.holdSamples) {
			event.fired = true;
			if (event.handler) {
				event.handler(*this);
			}
		}
	}


	// The hold of each event in samples at the current rate. A variable rate of zero gives no samples, and the loop does not run anyway.
	void UpdateHolds() {
		if constexpr (Has<Tag::Settled>) {
			settled.value.holdSamples = HoldSamples(settled.value.seconds, CurrentHertz());
		}
		if constexpr (Has<Tag::Unsettled>) {
			unsettled.value.holdSamples = HoldSamples(unsettled.value.seconds, CurrentHertz());
		}
	}


	// The sampling rate in hertz of the loop as it runs now.
	uint32 CurrentHertz() const {
		if constexpr (Has<Tag::VariableRate>) {
			return rate.value.frequency;
		} else {
			return configFrequency;
		}
	}


	// The smallest count of samples whose time reaches seconds at hertz. The product is set up in the real type of the setup, so a hold
	// that is beyond the range of Type (200 samples in iq24) is still counted.
	static uint32 HoldSamples(Type seconds, uint32 hertz) {
		using Real = SetupReal<Type>;
		Real samples = static_cast<Real>(seconds) * static_cast<Real>(hertz);
		uint32 whole = static_cast<uint32>(samples);
		if (static_cast<Real>(whole) < samples) {
			return whole + 1;
		}
		return whole;
	}
};


}
