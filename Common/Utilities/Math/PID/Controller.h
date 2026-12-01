#pragma once
#include <Utilities/Callback/Delegate.h>
#include <Utilities/Math/FOC/RampController.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/MathUtilities.h>
#include <Utilities/Math/PID/Builder.h>
#include <Utilities/Math/PID/GainTable.h>
#include <Utilities/Math/Setters.h>
#include <Utilities/Math/Signal/Range.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <concepts>
#include <cstddef>


// A PID controller whose modules are chosen by its configuration (PID::Builder). Controller<Make> takes a function that returns the
// builder: Controller<+[] { return PID::Builder<float>().Proportional(1.0f).Integral(2.0f).FixedRate(1000); }>. A module that is not
// in the builder has no code, no field and no setter.
//
// Equations: Astrom and Hagglund, PID Controllers: Theory, Design and Tuning, 2nd ed., ISA 1995 (the set-point weighting, the
// integral, the filtered derivative and the anti-windup sections). The discrete forms are in the wiki page Common/Utilities/Math/PID.
namespace PID {


// The run-time setters' types and checks are shared with the other control blocks (Setters.h). PID's spellings are kept.
using Setters::FreezeState;
using Setters::SetterValue;
using Setters::ToNumber;
using Setters::ValueFits;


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


// The derivative filter: D(k) = gain (s(k) - s(k-1)) + feedback D(k-1), with gain = Kd N / (1 + p), feedback = 1 / (1 + p) and p = N Ts.
// The coefficients are set up in the real type of the setup, and the change is multiplied by the stored gain alone, so no Kd change / Ts
// intermediate is formed.
template<typename Type>
struct FilterState {
	Type gain = Type(0);
	Type feedback = Type(0);
	Type output = Type(0);
};


// The interval of the output and the integrator limits. PID's spelling is kept; the type is Signal::Range.
using Signal::Range;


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
	// The number a step's terms are summed in: an IQ type sums in a 64-bit raw value of its scale, a float or double in the type itself.
	using Sum = std::conditional_t<IQType<Type>, int64, Type>;


	template<typename Module>
	static constexpr bool Has = Config::template Has<Module>;


	// A gain is a constant of its module only without a GainSchedule, which supplies the gains of all three terms.
	static constexpr bool constantProportional = Has<Tag::Proportional> && !Has<Tag::GainSchedule>;
	static constexpr bool constantIntegral = Has<Tag::Integral> && !Has<Tag::GainSchedule>;
	static constexpr bool constantDerivative = Has<Tag::Derivative> && !Has<Tag::GainSchedule>;
	// An IQ derivative without a filter or a schedule keeps the step coefficient Kd / Ts, so a short period is not a quotient by a few LSB.
	static constexpr bool stepDerivative = Has<Tag::Derivative> && IQType<Type> && !Has<Tag::DerivativeFilter> && !Has<Tag::GainSchedule>;
	// An IQ schedule keeps, for every row, the coefficients Ki Ts and Kd / Ts at the current rate: a scheduled step never divides by Ts.
	static constexpr bool stepSchedule = Has<Tag::GainSchedule> && IQType<Type>;


private:
	// The configured values, each read from the builder as a constant expression. A value becomes an immediate in the code or the
	// initial value of a field, and the builder object is not in the image. A value of a module that is not in the builder is never read.
	static constexpr Type configProportional = Make().settings.proportional;
	static constexpr Type configIntegral = Make().settings.integral;
	static constexpr Type configDerivative = Make().settings.derivative;
	static constexpr SetupReal<Type> configDerivativeReal = Make().settings.derivativeReal;
	static constexpr SetupReal<Type> configIntegralReal = Make().settings.integralReal;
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
	// The rows of the schedule with their step coefficients (an IQ schedule), or a one-row table that is never used.
	using ScheduleSteps = std::conditional_t<Has<Tag::GainSchedule>, typename Config::ScheduleType, Table<Type, 1>>;
	static constexpr std::size_t scheduleRows = std::extent_v<decltype(ScheduleSteps::rows)>;
	static_assert(Make().Check(), "PID: the builder does not pass its rules");


	Type reference = Type(0);
	Type feedback = Type(0);
	Type output = Type(0);

	[[no_unique_address]] Part<Tag::Proportional, constantProportional, Type> proportional;
	[[no_unique_address]] Part<Tag::Integral, constantIntegral, Type> integralGain;
	[[no_unique_address]] Part<Tag::Integral, Has<Tag::Integral>, Type> integrator;
	[[no_unique_address]] Part<Tag::Derivative, constantDerivative, Type> derivativeGain;
	[[no_unique_address]] Part<Tag::Derivative, stepDerivative, Type> derivativeStep;
	[[no_unique_address]] Part<Tag::Derivative, stepDerivative, SetupReal<Type>> derivativeValue;
	[[no_unique_address]] Part<Tag::GainSchedule, stepSchedule, ScheduleSteps> scheduleSteps;
	// The last source of the derivative in the position form: the velocity form keeps no source, since its history is in velocity.
	[[no_unique_address]] Part<Tag::Derivative, Has<Tag::Derivative> && !Has<Tag::Velocity>, Sum> previousSource;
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
	[[no_unique_address]] Part<Tag::Velocity, Has<Tag::Velocity>, VelocityState<Sum>> velocity;
	[[no_unique_address]] Part<Tag::Settled, Has<Tag::Settled>, EventState<Type, Controller>> settled;
	[[no_unique_address]] Part<Tag::Unsettled, Has<Tag::Unsettled>, EventState<Type, Controller>> unsettled;


public:
	constexpr Controller() {
		if constexpr (constantProportional) {
			proportional.value = configProportional;
		}
		if constexpr (constantIntegral) {
			integralGain.value = ConfigIntegralValue();
		}
		if constexpr (constantDerivative) {
			derivativeGain.value = configDerivative;
		}
		if constexpr (stepDerivative) {
			derivativeValue.value = configDerivativeReal;
			derivativeStep.value = ConfigDerivativeStep();
		}
		if constexpr (stepSchedule) {
			FormScheduleSteps(InitialSamplingTime(), scheduleSteps.value);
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
		if constexpr (Has<Tag::DerivativeFilter>) {
			// The constructor takes the coefficients as they are; a value beyond the range was refused at compile time (fixed rate).
			FilterCoefficientsAt(InitialSamplingTime(), derivativeFilter.value.gain, derivativeFilter.value.feedback);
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
		Sum wrapped = WrappedError();
		Sum error = Signed(wrapped);

		if constexpr (Has<Tag::Velocity>) {
			// The velocity form keeps its error history in Sum, so its error is not narrowed.
			ResolveVelocity(error, dt);
		} else {
			ResolvePosition(wrapped, error, dt);
		}

		if constexpr (Has<Tag::TrackError>) {
			trackError.value = Narrow(error);
		}

		ProcessEvents(Narrow(error));
		return *this;
	}


	Type Get() const {
		return output;
	}


	// The integrator state after the last update, in the controller's type. A clamp of the integrator leaves it exactly at its limit.
	Type GetIntegral() const requires (Has<Tag::Integral>) {
		return integrator.value;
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
		if constexpr (Has<Tag::Derivative> && !Has<Tag::Velocity>) {
			previousSource.value = Wide(Type(0));
		}
		if constexpr (Has<Tag::DerivativeFilter>) {
			derivativeFilter.value.output = Type(0);
		}
		if constexpr (Has<Tag::TrackError>) {
			trackError.value = Type(0);
		}
		if constexpr (Has<Tag::Velocity>) {
			velocity.value = VelocityState<Sum>{};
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


	// The answer of TrySetProportional for a value, without setting anything: a value the number type cannot hold is outOfRange.
	template<typename F> requires SetterValue<F, Type>
	ResultStatus CheckProportional(F value) const requires (Has<Tag::Proportional> && !Has<Tag::GainSchedule>) {
		if (!ValueFits<Type>(value)) {
			return ResultStatus::outOfRange;
		}
		return ResultStatus::ok;
	}


	// The proportional gain for a value computed at run time. A value the number type cannot hold is refused with outOfRange and the old
	// gain stays. SetProportional keeps the chaining form for a constant of the number type.
	template<typename F> requires SetterValue<F, Type>
	ResultStatus TrySetProportional(F value) requires (Has<Tag::Proportional> && !Has<Tag::GainSchedule>) {
		ResultStatus status = CheckProportional(value);
		if (status != ResultStatus::ok) {
			return status;
		}
		proportional.value = ToNumber<Type>(value);
		return ResultStatus::ok;
	}


	// The integral gain. With a fixed rate the stored coefficient Ki Ts is formed here, in the real type of the setup, and a coefficient
	// beyond the range of the number type is refused with outOfRange; the old gain stays. A variable rate stores Ki itself.
	// The answer of SetIntegral for a value, without setting anything.
	template<typename F> requires SetterValue<F, Type>
	ResultStatus CheckIntegral(F value) const requires (Has<Tag::Integral> && !Has<Tag::GainSchedule>) {
		if (!ValueFits<Type>(value)) {
			return ResultStatus::outOfRange;
		}
		if constexpr (!Has<Tag::VariableRate>) {
			SetupReal<Type> coefficient = static_cast<SetupReal<Type>>(value) * SamplingTimeReal();
			if (!ValueFits<Type>(coefficient)) {
				return ResultStatus::outOfRange;
			}
		}
		return ResultStatus::ok;
	}


	template<typename F> requires SetterValue<F, Type>
	ResultStatus SetIntegral(F value) requires (Has<Tag::Integral> && !Has<Tag::GainSchedule>) {
		ResultStatus status = CheckIntegral(value);
		if (status != ResultStatus::ok) {
			return status;
		}
		if constexpr (Has<Tag::VariableRate>) {
			integralGain.value = ToNumber<Type>(value);
		} else {
			integralGain.value = RealFrom<Type>(static_cast<SetupReal<Type>>(value) * SamplingTimeReal());
		}
		return ResultStatus::ok;
	}


	// The derivative gain. With a derivative filter the stored coefficient is recomputed: a gain whose coefficient is beyond the range of the
	// number type is refused with outOfRange, and the old gain stays.
	// The answer of SetDerivative for a value, without setting anything: a value whose filter coefficient or step coefficient is beyond the
	// range of the number type is outOfRange.
	template<typename F> requires SetterValue<F, Type>
	ResultStatus CheckDerivative(F value) const requires (Has<Tag::Derivative> && !Has<Tag::GainSchedule>) {
		if (!ValueFits<Type>(value)) {
			return ResultStatus::outOfRange;
		}
		if constexpr (Has<Tag::DerivativeFilter>) {
			using Real = SetupReal<Type>;
			Real corner = static_cast<Real>(configFilterFrequency);
			Real coefficient = static_cast<Real>(ToNumber<Type>(value)) * corner / (Real(1) + corner * SamplingTimeReal());
			if (!ValueFits<Type>(coefficient)) {
				return ResultStatus::outOfRange;
			}
		}
		if constexpr (stepDerivative) {
			Type step = Type(0);
			if (!DerivativeStepAt(static_cast<SetupReal<Type>>(value), SamplingTimeReal(), step)) {
				return ResultStatus::outOfRange;
			}
		}
		return ResultStatus::ok;
	}


	template<typename F> requires SetterValue<F, Type>
	ResultStatus SetDerivative(F value) requires (Has<Tag::Derivative> && !Has<Tag::GainSchedule>) {
		ResultStatus status = CheckDerivative(value);
		if (status != ResultStatus::ok) {
			return status;
		}
		derivativeGain.value = ToNumber<Type>(value);
		if constexpr (Has<Tag::DerivativeFilter>) {
			StoreFilterCoefficients(SamplingTimeReal());
		}
		if constexpr (stepDerivative) {
			derivativeValue.value = static_cast<SetupReal<Type>>(value);
			Type step = Type(0);
			DerivativeStepAt(derivativeValue.value, SamplingTimeReal(), step);
			derivativeStep.value = step;
		}
		return ResultStatus::ok;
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


	// The back-calculation gain Kb. A value beyond the range of the number type is refused with outOfRange; a gain outside 0 < Kb Ts < 2 at
	// the current rate with invalidParameter. The old gain stays on a refusal. A variable rate of zero accepts any gain above zero.
	template<typename F> requires SetterValue<F, Type>
	ResultStatus SetBackCalculation(F value) requires (Has<Tag::BackCalculation>) {
		if (!ValueFits<Type>(value)) {
			return ResultStatus::outOfRange;
		}
		Type gain = ToNumber<Type>(value);
		if (!BackCalculationStableAt(gain, CurrentHertz())) {
			return ResultStatus::invalidParameter;
		}
		backCalculation.value = gain;
		return ResultStatus::ok;
	}


	// While tracking is on, the output is value and the integrator follows it, so the output does not step when tracking ends.
	Controller& SetTracking(bool active, Type value) requires (Has<Tag::Tracking>) {
		tracking.value.active = active;
		tracking.value.value = value;
		return *this;
	}


	// The schedule value that selects the gains. With a derivative filter the stored coefficient follows the gain of the row: a value whose
	// coefficient is beyond the range is refused with outOfRange, and the old value stays.
	template<typename F> requires SetterValue<F, Type>
	ResultStatus SetScheduleValue(F value) requires (Has<Tag::GainSchedule>) {
		if (!ValueFits<Type>(value)) {
			return ResultStatus::outOfRange;
		}
		Type previous = scheduleValue.value;
		scheduleValue.value = ToNumber<Type>(value);
		if constexpr (Has<Tag::DerivativeFilter>) {
			ResultStatus status = StoreFilterCoefficients(SamplingTimeReal());
			if (status != ResultStatus::ok) {
				scheduleValue.value = previous;
				return status;
			}
		}
		return ResultStatus::ok;
	}


	// The sampling rate of a variable-rate loop. Zero stops the loop: Resolve keeps the output. A rate at which the derivative filter's
	// coefficient is beyond the range (outOfRange), or the back-calculation gain reaches Kb Ts = 2 (invalidParameter), is refused, and the
	// rate stays as it was.
	ResultStatus SetSamplingFrequency(uint32 hertz) requires (Has<Tag::VariableRate>) {
		ResultStatus status = CheckSamplingFrequency(hertz);
		if (status != ResultStatus::ok) {
			return status;
		}

		using Real = SetupReal<Type>;
		rate.value.frequency = hertz;
		rate.value.time = RealFrom<Type>(Real(1) / static_cast<Real>(hertz));
		if constexpr (Has<Tag::DerivativeFilter>) {
			Type filterGain = Type(0);
			Type filterFeedback = Type(0);
			FilterCoefficientsAt(Real(1) / static_cast<Real>(hertz), filterGain, filterFeedback);
			derivativeFilter.value.gain = filterGain;
			derivativeFilter.value.feedback = filterFeedback;
		}
		if constexpr (stepDerivative) {
			Type step = Type(0);
			DerivativeStepAt(derivativeValue.value, Real(1) / static_cast<Real>(hertz), step);
			derivativeStep.value = step;
		}
		if constexpr (stepSchedule) {
			FormScheduleSteps(Real(1) / static_cast<Real>(hertz), scheduleSteps.value);
		}
		UpdateHolds();
		return ResultStatus::ok;
	}


	// The refusal of a rate, without applying it. Zero is invalidParameter: a loop stops with Freezable, not with a rate. A period that is
	// zero in the type (PeriodFitsRate) is outOfRange, as is a derivative filter's coefficient beyond the range. A back-calculation gain
	// that reaches Kb Ts = 2 is invalidParameter. Cascade::SetTickFrequency checks every level with this before it applies any.
	ResultStatus CheckSamplingFrequency(uint32 hertz) const requires (Has<Tag::VariableRate>) {
		if (hertz == 0) {
			return ResultStatus::invalidParameter;
		}
		if (!PeriodFitsRate<Type>(hertz)) {
			return ResultStatus::outOfRange;
		}
		if constexpr (Has<Tag::DerivativeFilter>) {
			Type filterGain = Type(0);
			Type filterFeedback = Type(0);
			if (!FilterCoefficientsAt(SetupReal<Type>(1) / static_cast<SetupReal<Type>>(hertz), filterGain, filterFeedback)) {
				return ResultStatus::outOfRange;
			}
		}
		if constexpr (stepDerivative) {
			Type step = Type(0);
			if (!DerivativeStepAt(derivativeValue.value, SetupReal<Type>(1) / static_cast<SetupReal<Type>>(hertz), step)) {
				return ResultStatus::outOfRange;
			}
		}
		if constexpr (stepSchedule) {
			ScheduleSteps steps{};
			if (!FormScheduleSteps(SetupReal<Type>(1) / static_cast<SetupReal<Type>>(hertz), steps)) {
				return ResultStatus::outOfRange;
			}
		}
		if constexpr (Has<Tag::BackCalculation>) {
			if (!BackCalculationStableAt(backCalculation.value, hertz)) {
				return ResultStatus::invalidParameter;
			}
		}
		return ResultStatus::ok;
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
	// True when the back-calculation gain keeps the integrator stable at a rate: 0 < Kb Ts < 2, with Ts = 1 / rate. A rate of zero
	// accepts any gain above zero, since the loop does not run.
	bool BackCalculationStableAt(Type gain, uint32 hertz) const {
		if (!(gain > Type(0))) {
			return false;
		}
		if (hertz == 0) {
			return true;
		}
		using Real = SetupReal<Type>;
		return static_cast<Real>(gain) < Real(2) * static_cast<Real>(hertz);
	}


	// The sampling time of the loop in the real type of the setup: 1 / rate for a variable rate (one until a rate is set), 1 / hertz for a
	// fixed one.
	SetupReal<Type> SamplingTimeReal() const {
		using Real = SetupReal<Type>;
		if constexpr (Has<Tag::VariableRate>) {
			return rate.value.frequency > 0 ? Real(1) / static_cast<Real>(rate.value.frequency) : Real(1);
		} else {
			return Real(1) / static_cast<Real>(configFrequency);
		}
	}


	// The derivative filter's coefficients at a sampling time, set up in the real type: gain = Kd N / (1 + p) and feedback = 1 / (1 + p),
	// with p = N Ts. Returns false when the gain is beyond the range of the number type; the coefficients are then the rounded values.
	bool FilterCoefficientsAt(SetupReal<Type> samplingTime, Type& gain, Type& feedback) const {
		using Real = SetupReal<Type>;
		Real corner = static_cast<Real>(configFilterFrequency);
		Real denominator = Real(1) + corner * samplingTime;
		Real coefficient = static_cast<Real>(DerivativeGain()) * corner / denominator;
		gain = RealFrom<Type>(coefficient);
		feedback = RealFrom<Type>(Real(1) / denominator);
		return ValueFits<Type>(coefficient);
	}


	// Stores the filter's coefficients at a sampling time, or refuses with outOfRange and keeps the stored ones.
	ResultStatus StoreFilterCoefficients(SetupReal<Type> samplingTime) {
		if constexpr (Has<Tag::DerivativeFilter>) {
			Type gain = Type(0);
			Type feedback = Type(0);
			if (!FilterCoefficientsAt(samplingTime, gain, feedback)) {
				return ResultStatus::outOfRange;
			}
			derivativeFilter.value.gain = gain;
			derivativeFilter.value.feedback = feedback;
		}
		return ResultStatus::ok;
	}


	// The sampling time of the loop: a constant for a fixed rate, the stored value for a variable one.
	Type SamplingTime() const {
		if constexpr (Has<Tag::VariableRate>) {
			return rate.value.time;
		} else {
			return RealFrom<Type>(SetupReal<Type>(1) / static_cast<SetupReal<Type>>(configFrequency));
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


	// The coefficient of the integral step at build time: Ki Ts for a fixed rate with a constant gain (formed in the real type of the setup,
	// then stored), and Ki itself for a variable rate, which multiplies the step time at each call.
	static constexpr Type ConfigIntegralValue() {
		if constexpr (Has<Tag::VariableRate>) {
			return configIntegral;
		} else {
			return RealFrom<Type>(configIntegralReal * (SetupReal<Type>(1) / static_cast<SetupReal<Type>>(configFrequency)));
		}
	}


	// The step coefficient Kd / Ts of a fixed rate at build time, or Kd for a variable rate (dt is one until a rate is set).
	static constexpr Type ConfigDerivativeStep() {
		if constexpr (Has<Tag::VariableRate>) {
			return RealFrom<Type>(configDerivativeReal);
		} else {
			return RealFrom<Type>(configDerivativeReal / (SetupReal<Type>(1) / static_cast<SetupReal<Type>>(configFrequency)));
		}
	}


	// The step coefficients Ki Ts and Kd / Ts of every schedule row at a sampling time, formed in the real type of the setup from the rows.
	// False when a coefficient is beyond the range of the type (the table then holds the rounded values, and the setters refuse).
	static bool FormScheduleSteps(SetupReal<Type> samplingTime, ScheduleSteps& steps) {
		bool fits = true;
		if constexpr (stepSchedule) {
			for (std::size_t row = 0; row < scheduleRows; ++row) {
				SetupReal<Type> integralStep = static_cast<SetupReal<Type>>(configSchedule.rows[row].integral) * samplingTime;
				SetupReal<Type> derivativeStep = static_cast<SetupReal<Type>>(configSchedule.rows[row].derivative) / samplingTime;
				// A filtered derivative does not use Kd / Ts, so only the integral's coefficient is checked for it.
				fits = fits && ValueFits<Type>(integralStep) && (Has<Tag::DerivativeFilter> || ValueFits<Type>(derivativeStep));
				steps.rows[row].x = configSchedule.rows[row].x;
				steps.rows[row].proportional = RealFrom<Type>(integralStep);
				steps.rows[row].derivative = RealFrom<Type>(derivativeStep);
			}
		}
		return fits;
	}


	// The stored step coefficient Kd / Ts, formed in the real type of the setup and rounded to the type: false when it is beyond the range of
	// the type (the setters refuse with outOfRange and keep the old value). The division is in the real type, so the period is not rounded
	// to the type first.
	static bool DerivativeStepAt(SetupReal<Type> gain, SetupReal<Type> samplingTime, Type& step) {
		SetupReal<Type> coefficient = gain / samplingTime;
		step = RealFrom<Type>(coefficient);
		return ValueFits<Type>(coefficient);
	}


	// The integral step of one call, as a Sum. A constant gain at a fixed rate is one product of the stored coefficient Ki Ts and the error.
	// Otherwise the step is the product of (Ki dt) and the error, so the first product is Ki dt, which is no larger than Ki.
	Sum IntegralStep(Sum error, Type dt) const {
		if constexpr (stepSchedule) {
			return ProductOfExact(ScheduledGain(scheduleSteps.value, scheduleValue.value, GainColumn::Proportional), error);
		} else if constexpr (Has<Tag::GainSchedule> || Has<Tag::VariableRate>) {
			return ProductOfExact(IntegralGain() * dt, error);
		} else {
			return ProductOfExact(integralGain.value, error);
		}
	}


	// The error with the sign of the controller: feedback minus reference for an inverted plant, reference minus feedback otherwise.
	template<typename Value>
	Value Signed(Value value) const {
		if constexpr (Has<Tag::Inverted>) {
			return -value;
		} else {
			return value;
		}
	}


	// The reference minus the feedback, in Sum: an IQ difference of two raw values is formed wide, so it is not saturated, and a
	// cyclic input wraps it into half a cycle on either side. A dead zone changes the path that the error takes around the zone.
	// The clamped form of a dead zone does not wrap the error.
	Sum WrappedError() const {
		Sum error = Wide(reference) - Wide(feedback);

		if constexpr (!Has<Tag::CyclicInput> || Has<Tag::DeadZoneClamped>) {
			return error;
		} else {
			using std::min;
			using std::max;

			Sum full = Wide(FullCycle());
			Sum half = full / Sum(2);

			if (error > half) {
				error -= full;
			} else if (error < -half) {
				error += full;
			}

			if constexpr (Has<Tag::DeadZone>) {
				if (feedback >= configZoneStart && feedback <= configZoneEnd) {
					return error;
				}

				Sum fedBack = Wide(feedback);
				Sum endFeedback = error + fedBack;
				Sum pathStart = min(endFeedback, fedBack);
				Sum pathEnd = max(endFeedback, fedBack);

				Sum deadStart = Wide(configZoneStart);
				Sum deadEnd = Wide(configZoneEnd);

				// The path can leave the cyclic range on either side; the zone repeats one cycle further out on that side.
				if (pathEnd > Wide(configCycleMax)) {
					deadStart += full;
					deadEnd += full;
				} else if (pathStart < Wide(configCycleMin)) {
					deadStart -= full;
					deadEnd -= full;
				}

				if (deadStart < pathEnd && deadEnd > pathStart) {
					if (error < Sum(0)) {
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
	Sum WrapChange(Sum change) const {
		Sum full = Wide(FullCycle());
		Sum half = full / Sum(2);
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


	// The sum of a step is formed in Sum. An IQ type sums in its wide raw value, so a product beyond the range of the type does not
	// saturate before the sum is complete, and Narrow saturates the sum once. A float or double is its own sum.
	//
	// Bound of the sum (IQ). The wide terms of a step are P, D and I: each is a ProductOf, ProductOfWide, QuotientOf or ScaledBy result,
	// clamped to +-2^(62 - Q) raw by Bounded. The feedforward and the stored integrator state are int32 values (the type's own range).
	// So the sum of a step is at most 3 * 2^(62 - Q) + 2 * 2^31 = 3 * 2^(62 - Q) + 2^32 in magnitude, below 2^63 for every Q, and no
	// addition in a step overflows. The reason for the clamp is the 64-bit range: a product of two IQ raws is at most 2^62, so a term
	// formed from one is exact until it is clamped here. In real units the term bound is +-2^(62 - 2Q), about +-16384 for iq24, which
	// lies far outside the range of the type (+-128). A clamp changes a term only beyond that bound, so a sum of terms within the bound
	// is exact; a sum with a term beyond the bound is wrong only when an opposing term brings it back inside the range, which the wiki
	// states.
	static Sum Bounded(Sum value) {
		if constexpr (IQType<Type>) {
			constexpr Sum limit = Sum(1) << (62 - Type::q);
			return value > limit ? limit : (value < -limit ? -limit : value);
		} else {
			return value;
		}
	}


	static Sum Wide(Type value) {
		if constexpr (IQType<Type>) {
			return static_cast<int64>(value.raw);
		} else {
			return value;
		}
	}


	static Type Narrow(Sum value) {
		if constexpr (IQType<Type>) {
			return Type::FromWide(value);
		} else {
			return value;
		}
	}


	static Sum ProductOf(Type left, Type right) {
		if constexpr (IQType<Type>) {
			return Bounded(left.WideMultiply(right));
		} else {
			return left * right;
		}
	}


	// The product of a gain and an error, which is a difference of two raw values of the type, so |value| is at most 2^32 - 1 raw. An IQ
	// product is exact (WideScaleExact), and the product is clamped as ProductOf clamps it. A float is the product.
	static Sum ProductOfExact(Type gain, Sum value) {
		if constexpr (IQType<Type>) {
			return Bounded(Type::WideScaleExact(value, gain));
		} else {
			return gain * value;
		}
	}


	// The product of a gain and a difference, up to 2^34 in magnitude: the derivative change, the velocity form's first and second
	// differences, and a weighted error (the error less a weighted reference). An IQ product is exact (WideScaleSplit), so a difference
	// beyond 2^32 raw is not clamped before the product; the product is then clamped as ProductOf clamps it. A float is the product.
	static Sum ProductOfWide(Type gain, Sum value) {
		if constexpr (IQType<Type>) {
			return Bounded(Type::WideScaleSplit(value, gain));
		} else {
			return gain * value;
		}
	}


	static Sum ScaledBy(Sum value, Type factor) {
		if constexpr (IQType<Type>) {
			return Bounded(Type::WideScale(value, factor));
		} else {
			return value * factor;
		}
	}


	// The quotient of a sum by a sampling time. The sampling time is never zero here: a fixed rate's period is at least one LSB (the
	// builder checks it), and a variable rate with a period of zero keeps its state before any step (Resolve).
	static Sum QuotientOf(Sum value, Type divisor) {
		if constexpr (IQType<Type>) {
			return Bounded(Type::WideDivide(value, divisor));
		} else {
			return value / divisor;
		}
	}


	static Sum ClampSum(Sum value, Type minimum, Type maximum) {
		return std::clamp(value, Wide(minimum), Wide(maximum));
	}


	// The sum saturated by the output limits, or the sum itself without them.
	Sum SaturateSum(Sum value) const {
		if constexpr (Has<Tag::OutputLimits>) {
			return ClampSum(value, outputLimits.value.minimum, outputLimits.value.maximum);
		} else {
			return value;
		}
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
	// filter it is D(k) = Kd N (s(k) - s(k-1)) / (1 + p) + D(k-1) / (1 + p), p = N Ts (the low-pass of corner N, in backward Euler, of the
	// derivative). The change is wrapped first, so a cyclic filtered derivative is the filter of the unwrapped signal.
	Sum DerivativeTerm(Sum wrapped, Sum error, Type dt) {
		if constexpr (!Has<Tag::Derivative>) {
			return Wide(Type(0));
		} else {
			Sum source = error;
			if constexpr (Has<Tag::DerivativeOnMeasurement>) {
				source = Signed(Wide(Type(0)) - Wide(feedback));
			} else if constexpr (Has<Tag::SetpointWeights>) {
				source = Signed(wrapped - ProductOfExact(Type(1) - configSetpointDerivative, Wide(reference)));
			}

			Sum change = source - previousSource.value;
			previousSource.value = source;
			if constexpr (Has<Tag::CyclicInput>) {
				change = WrapChange(change);
			}

			if constexpr (Has<Tag::DerivativeFilter>) {
				// The stored gain multiplies the change alone, and the previous output is weighted by the feedback. The output is the state of
				// the filter, so it is stored in the type: the sum of the two products is saturated once there.
				Type filtered = Narrow(
					ProductOfWide(derivativeFilter.value.gain, change) + ProductOf(derivativeFilter.value.feedback, derivativeFilter.value.output));
				derivativeFilter.value.output = filtered;
				return Wide(filtered);
			} else if constexpr (stepSchedule) {
				return ProductOfWide(ScheduledGain(scheduleSteps.value, scheduleValue.value, GainColumn::Derivative), change);
			} else if constexpr (stepDerivative) {
				return ProductOfWide(derivativeStep.value, change);
			} else {
				return QuotientOf(ProductOfWide(DerivativeGain(), change), dt);
			}
		}
	}


	// The position form: u = P + I + D + ff, saturated and rate-limited. The integrator is updated with the anti-windup of the builder.
	void ResolvePosition(Sum wrapped, Sum error, Type dt) {
		Sum base = Wide(Type(0));

		if constexpr (Has<Tag::Proportional>) {
			// The error is a difference of two raw values, so its product is exact. A weighted error is a difference that includes a product,
			// which can exceed 2^32 raw, so its product is split.
			if constexpr (Has<Tag::SetpointWeights>) {
				Sum proportionalError = Signed(wrapped - ProductOfExact(Type(1) - configSetpointProportional, Wide(reference)));
				base = ProductOfWide(ProportionalGain(), proportionalError);
			} else {
				base = ProductOfExact(ProportionalGain(), error);
			}
		}

		base += DerivativeTerm(wrapped, error, dt);

		if constexpr (Has<Tag::Feedforward>) {
			base += Wide(feedforward.value);
		}

		if constexpr (Has<Tag::Tracking>) {
			if (tracking.value.active) {
				output = tracking.value.value;
				if constexpr (Has<Tag::Integral>) {
					integrator.value = Narrow(Wide(tracking.value.value) - base);
				}
				return;
			}
		}

		Sum next = base;
		if constexpr (Has<Tag::Integral>) {
			Type previous = integrator.value;
			Sum candidate = Wide(previous) + IntegralStep(error, dt);

			if constexpr (Has<Tag::ConditionalIntegration>) {
				Sum unsaturated = base + Wide(previous);
				bool aboveMaximum = unsaturated > Wide(outputLimits.value.maximum) && error > Wide(Type(0));
				bool belowMinimum = unsaturated < Wide(outputLimits.value.minimum) && error < Wide(Type(0));
				if (aboveMaximum || belowMinimum) {
					candidate = Wide(previous);
				}
			}

			if constexpr (Has<Tag::IntegratorLimits>) {
				candidate = ClampSum(candidate, integratorLimits.value.minimum, integratorLimits.value.maximum);
			}

			if constexpr (Has<Tag::BackCalculation>) {
				Sum unsaturated = base + candidate;
				Sum excess = SaturateSum(unsaturated) - unsaturated;
				candidate += ScaledBy(excess, backCalculation.value * dt);
				if constexpr (Has<Tag::IntegratorLimits>) {
					candidate = ClampSum(candidate, integratorLimits.value.minimum, integratorLimits.value.maximum);
				}
			}

			Type stored = Narrow(candidate);
			integrator.value = stored;
			next = base + Wide(stored);
		}

		Type result = Saturate(Narrow(next));

		if constexpr (Has<Tag::OutputRateLimit>) {
			result = RampController<Type>::Ramper(result, output, configRateLimit * dt);
		}

		output = result;
	}


	// The velocity form: u(k) = u(k-1) + Kp (e - e1) + Ki dt e + Kd (e - 2 e1 + e2) / dt, saturated and rate-limited. The error history and
	// the change are wide, so an error beyond the range of the type is not saturated; the output is narrowed once, at the end.
	void ResolveVelocity(Sum error, Type dt) {
		Sum change = Wide(Type(0));

		if constexpr (Has<Tag::Proportional>) {
			// The first difference of two errors is up to 2^33 raw, so its product is split.
			change += ProductOfWide(ProportionalGain(), error - velocity.value.previous);
		}
		if constexpr (Has<Tag::Integral>) {
			change += IntegralStep(error, dt);
		}
		if constexpr (Has<Tag::Derivative>) {
			Sum second = error - Sum(2) * velocity.value.previous + velocity.value.beforePrevious;
			if constexpr (stepSchedule) {
				change += ProductOfWide(ScheduledGain(scheduleSteps.value, scheduleValue.value, GainColumn::Derivative), second);
			} else if constexpr (stepDerivative) {
				change += ProductOfWide(derivativeStep.value, second);
			} else {
				change += QuotientOf(ProductOfWide(DerivativeGain(), second), dt);
			}
		}

		Type next = Saturate(Narrow(Wide(output) + change));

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
	constexpr void UpdateHolds() {
		if constexpr (Has<Tag::Settled>) {
			settled.value.holdSamples = HoldSamples(settled.value.seconds, CurrentHertz());
		}
		if constexpr (Has<Tag::Unsettled>) {
			unsettled.value.holdSamples = HoldSamples(unsettled.value.seconds, CurrentHertz());
		}
	}


	// The sampling rate in hertz of the loop as it runs now.
	constexpr uint32 CurrentHertz() const {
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
