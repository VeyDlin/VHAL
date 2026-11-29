#pragma once
#include <Utilities/CompileTime/Require.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/NumberRange.h>
#include <Utilities/Math/PID/GainTable.h>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <type_traits>


// The configuration of a PID controller. A builder is a chain of module calls: its type is the set of the modules it holds, and
// the controller of Controller<Make> has a member, or a run-time setter, only for the modules of that set. A module that is not
// chosen has no code and no field in the image.
//
// The rules between modules (a module that needs another one, two modules that exclude each other) are checked on the finished
// builder, so the modules can be given in any order. Every message starts with "PID: ".
namespace PID {


// True when the period 1 / hertz of a rate is not zero in the number type: a floating type always has one, and an IQ type has one when the
// period is at least one LSB. A rate of zero has no period, so it is not a rate that fits.
template<typename Type>
constexpr bool PeriodFitsRate(uint32 hertz) {
	if constexpr (std::floating_point<Type>) {
		return hertz > 0;
	} else {
		double period = hertz > 0 ? 1.0 / static_cast<double>(hertz) : 0.0;
		return period * static_cast<double>(int64(1) << Type::q) >= 1.0;
	}
}


// The modules. Each is a type, so the set of a builder is a list of types.
namespace Tag {


struct Proportional {};
struct Integral {};
struct Derivative {};
struct DerivativeFilter {};
struct DerivativeOnMeasurement {};
struct SetpointWeights {};
struct Feedforward {};
struct Inverted {};
struct OutputLimits {};
struct OutputRateLimit {};
struct IntegratorLimits {};
struct ConditionalIntegration {};
struct BackCalculation {};
struct Tracking {};
struct CyclicInput {};
struct DeadZone {};
struct DeadZoneClamped {};
struct Settled {};
struct Unsettled {};
struct GainSchedule {};
struct FixedRate {};
struct VariableRate {};
struct Freezable {};
struct TrackError {};
struct Velocity {};


}


// The constants of a builder: the values the controller reads when it is built. A value a setter changes at run time has its
// initial value here; the setter is declared only when its module is in the builder.
template<typename Type>
struct Settings {
	Type proportional = Type(0);
	Type integral = Type(0);
	Type derivative = Type(0);
	SetupReal<Type> derivativeReal = SetupReal<Type>(0);  // the derivative gain as given, for the step coefficient Kd / Ts
	SetupReal<Type> integralReal = SetupReal<Type>(0);    // the integral gain as given, for the step coefficient Ki Ts
	Type filterFrequency = Type(1);
	Type backCalculation = Type(0);
	Type outputMin = Type(0);
	Type outputMax = Type(1);
	Type rateLimit = Type(0);
	Type integratorMin = Type(0);
	Type integratorMax = Type(0);
	Type setpointProportional = Type(1);
	Type setpointDerivative = Type(1);
	Type cycleMin = Type(0);
	Type cycleMax = Type(0);
	Type zoneStart = Type(0);
	Type zoneEnd = Type(0);
	Type settledMin = Type(0);
	Type settledMax = Type(0);
	Type settledSeconds = Type(0);
	Type unsettledMin = Type(0);
	Type unsettledMax = Type(0);
	Type unsettledSeconds = Type(0);
	Type feedforward = Type(0);
	Type trackValue = Type(0);
	Type scheduleValue = Type(0);
	uint32 frequency = 0;
};


// The schedule of a builder without GainSchedule.
struct NoTable {
};


// True when a constant given to a method fits the number type: its magnitude is at most the largest magnitude of Type.
template<typename Type, std::floating_point F>
constexpr bool FitsType(F value) {
	F magnitude = value < F(0) ? -value : value;
	return static_cast<double>(magnitude) <= NumberRange<Type>::maxAbs;
}


// True when the derivative filter's coefficient Kd N / (1 + N Ts) fits the number type, for a derivative gain, a corner N in 1/s and a
// rate in hertz. The coefficient is the one the controller stores (Controller::SetupFilter), so the builder checks the same value.
template<typename Type>
constexpr bool FilterGainFits(double derivative, double corner, double hertz) {
	double gain = derivative * corner / (1.0 + corner / hertz);
	double magnitude = gain < 0.0 ? -gain : gain;
	return magnitude <= NumberRange<Type>::maxAbs;
}


// The rows of a schedule: each row's derivative gain must give a coefficient that fits. Without a schedule there is nothing to check.
template<typename Type>
constexpr bool ScheduleFilterFits(const NoTable&, double corner, double hertz) {
	return true;
}


template<typename Type, std::size_t Rows>
constexpr bool ScheduleFilterFits(const Table<Type, Rows>& table, double corner, double hertz) {
	for (std::size_t row = 0; row < Rows; ++row) {
		double derivative = static_cast<double>(static_cast<SetupReal<Type>>(table.rows[row].derivative));
		if (!FilterGainFits<Type>(derivative, corner, hertz)) {
			return false;
		}
	}
	return true;
}


// A chain of module calls. The methods of a module return the builder with that module added. The number type is given once,
// here; a float literal of a method is converted to Type by RealFrom.
template<typename Type, typename ScheduleT = NoTable, typename... Tags>
class Builder {
public:
	static_assert(HasRange<Type>, "PID: the number type has no range");

	using ValueType = Type;
	using ScheduleType = ScheduleT;


	// True when the builder holds the module.
	template<typename Module>
	static constexpr bool Has = (std::is_same_v<Module, Tags> || ...);


	Settings<Type> settings;
	ScheduleT schedule;


	constexpr Builder() = default;


	constexpr Builder(Settings<Type> values, ScheduleT table) : settings(values), schedule(table) {
	}


	// The rules between the modules, on the finished builder. Each Require names the module that is missing or in the way.
	// The derivative filter's coefficient at the fixed rate: from the constant Kd, or from each row of the schedule.
	constexpr bool FilterCoefficientsFit() const {
		using Real = SetupReal<Type>;
		double corner = static_cast<double>(static_cast<Real>(settings.filterFrequency));
		double hertz = static_cast<double>(settings.frequency);
		if constexpr (Has<Tag::GainSchedule>) {
			return ScheduleFilterFits<Type>(schedule, corner, hertz);
		} else {
			return FilterGainFits<Type>(static_cast<double>(static_cast<Real>(settings.derivative)), corner, hertz);
		}
	}


	// The period 1 / rate of a fixed rate is at least one LSB of an IQ type, so the sampling time is never zero in the type. A floating type
	// has no such rounding. The test is in double, which is exact for the period of an integer rate.
	constexpr bool PeriodFits() const {
		return PeriodFitsRate<Type>(settings.frequency);
	}


	// The step coefficients Ki Ts and Kd / Ts of every schedule row at a fixed rate fit the type (an IQ schedule; a schedule of a floating type
	// has no step coefficient, and no schedule has nothing to check).
	constexpr bool ScheduleStepsFit() const {
		if constexpr (std::is_same_v<ScheduleT, NoTable>) {
			return true;
		} else {
			double seconds = settings.frequency > 0 ? 1.0 / static_cast<double>(settings.frequency) : 0.0;
			if (!(seconds > 0.0)) {
				return true;
			}
			for (std::size_t row = 0; row < std::extent_v<decltype(schedule.rows)>; ++row) {
				double integralStep = static_cast<double>(static_cast<SetupReal<Type>>(schedule.rows[row].integral)) * seconds;
				double derivativeStep = static_cast<double>(static_cast<SetupReal<Type>>(schedule.rows[row].derivative)) / seconds;
				double integralMagnitude = integralStep < 0.0 ? -integralStep : integralStep;
				double derivativeMagnitude = derivativeStep < 0.0 ? -derivativeStep : derivativeStep;
				// A filtered derivative does not use Kd / Ts (its filter coefficient is checked by the filter's rule).
				if (integralMagnitude > NumberRange<Type>::maxAbs || (!Has<Tag::DerivativeFilter> && derivativeMagnitude > NumberRange<Type>::maxAbs)) {
					return false;
				}
			}
			return true;
		}
	}


	// The stored step coefficient Kd / Ts of an IQ derivative at a fixed rate, without a filter or a schedule, in the real type of the setup.
	constexpr bool DerivativeStepFits() const {
		double seconds = settings.frequency > 0 ? 1.0 / static_cast<double>(settings.frequency) : 0.0;
		if (!(seconds > 0.0)) {
			return true;
		}
		double step = static_cast<double>(settings.derivativeReal) / seconds;
		double magnitude = step < 0.0 ? -step : step;
		return magnitude <= NumberRange<Type>::maxAbs;
	}


	// The stored integral coefficient Ki Ts of a fixed rate with a constant gain, in the real type of the setup.
	constexpr bool IntegralStepFits() const {
		double gain = static_cast<double>(settings.integralReal);
		double seconds = settings.frequency > 0 ? 1.0 / static_cast<double>(settings.frequency) : 0.0;
		double step = gain * seconds;
		double magnitude = step < 0.0 ? -step : step;
		return magnitude <= NumberRange<Type>::maxAbs;
	}


	constexpr bool Check() const {
		Require<"PID: choose one sampling rate: FixedRate(hz) or VariableRate()">(Has<Tag::FixedRate> != Has<Tag::VariableRate>);

		Require<"PID: DeadZone needs CyclicInput(min, max)">(!Has<Tag::DeadZone> || Has<Tag::CyclicInput>);
		Require<"PID: DeadZoneClamped needs CyclicInput(min, max)">(!Has<Tag::DeadZoneClamped> || Has<Tag::CyclicInput>);
		Require<"PID: choose one dead zone form: DeadZone or DeadZoneClamped">(!Has<Tag::DeadZone> || !Has<Tag::DeadZoneClamped>);

		Require<"PID: IntegratorLimits needs Integral">(!Has<Tag::IntegratorLimits> || Has<Tag::Integral>);
		// The step coefficients of an IQ schedule at a fixed rate must fit the type (every row's Ki Ts and Kd / Ts).
		Require<"PID: a schedule row's coefficient Ki Ts or Kd / Ts is beyond the range of the number type">(
			!(Has<Tag::GainSchedule> && Has<Tag::FixedRate> && IQType<Type>) || ScheduleStepsFit());
		// The stored step coefficient Kd / Ts of an IQ derivative (no filter, no schedule, a fixed rate) must fit the type.
		Require<"PID: Derivative coefficient Kd / Ts is beyond the range of the number type">(
			!(Has<Tag::Derivative> && Has<Tag::FixedRate> && !Has<Tag::DerivativeFilter> && !Has<Tag::GainSchedule> && IQType<Type>) ||
			DerivativeStepFits());
		// A fixed rate's period must be at least one LSB of the type, so that the sampling time is not zero in the number type.
		Require<"PID: FixedRate period rounds to zero in the number type: choose a lower rate">(!Has<Tag::FixedRate> || PeriodFits());
		// The stored coefficient Ki Ts of a fixed rate with a constant gain is checked here; a variable rate multiplies Ki at each call.
		Require<"PID: Integral coefficient Ki Ts is beyond the range of the number type">(
			!Has<Tag::Integral> || Has<Tag::VariableRate> || Has<Tag::GainSchedule> || IntegralStepFits());
		Require<"PID: ConditionalIntegration needs Integral">(!Has<Tag::ConditionalIntegration> || Has<Tag::Integral>);
		Require<"PID: BackCalculation needs Integral">(!Has<Tag::BackCalculation> || Has<Tag::Integral>);
		Require<"PID: BackCalculation needs OutputLimits">(!Has<Tag::BackCalculation> || Has<Tag::OutputLimits>);
		// The discrete pole of the integrator is 1 - Kb Ts. It is stable for 0 < Kb Ts < 2, and a fixed rate fixes Ts here.
		Require<"PID: BackCalculation gain must be below 2 / Ts">(
			!Has<Tag::BackCalculation> || !Has<Tag::FixedRate> ||
			static_cast<double>(static_cast<SetupReal<Type>>(settings.backCalculation)) < 2.0 * settings.frequency);
		Require<"PID: ConditionalIntegration needs OutputLimits">(!Has<Tag::ConditionalIntegration> || Has<Tag::OutputLimits>);
		Require<"PID: choose one anti-windup method: ConditionalIntegration or BackCalculation">(
			!Has<Tag::ConditionalIntegration> || !Has<Tag::BackCalculation>);

		Require<"PID: DerivativeFilter needs Derivative">(!Has<Tag::DerivativeFilter> || Has<Tag::Derivative>);
		// The stored coefficient Kd N / (1 + N Ts) of a fixed rate is checked here; a variable rate checks it when the rate is set.
		Require<"PID: DerivativeFilter gain Kd N / (1 + N Ts) is beyond the range of the number type">(
			!Has<Tag::DerivativeFilter> || !Has<Tag::FixedRate> || FilterCoefficientsFit());
		Require<"PID: DerivativeOnMeasurement needs Derivative">(!Has<Tag::DerivativeOnMeasurement> || Has<Tag::Derivative>);
		Require<"PID: SetpointWeights needs Proportional">(!Has<Tag::SetpointWeights> || Has<Tag::Proportional>);
		Require<"PID: SetpointWeights is refused with CyclicInput: remove one of them">(
			!Has<Tag::SetpointWeights> || !Has<Tag::CyclicInput>);
		Require<"PID: OutputRateLimit needs OutputLimits">(!Has<Tag::OutputRateLimit> || Has<Tag::OutputLimits>);

		Require<"PID: Velocity has no IntegratorLimits: remove it">(!Has<Tag::Velocity> || !Has<Tag::IntegratorLimits>);
		Require<"PID: Velocity has no ConditionalIntegration: remove it">(!Has<Tag::Velocity> || !Has<Tag::ConditionalIntegration>);
		Require<"PID: Velocity has no BackCalculation: remove it">(!Has<Tag::Velocity> || !Has<Tag::BackCalculation>);
		Require<"PID: Velocity has no Tracking: remove it">(!Has<Tag::Velocity> || !Has<Tag::Tracking>);
		Require<"PID: Velocity has no Feedforward: remove it">(!Has<Tag::Velocity> || !Has<Tag::Feedforward>);
		Require<"PID: Velocity has no DerivativeFilter: remove it">(!Has<Tag::Velocity> || !Has<Tag::DerivativeFilter>);
		Require<"PID: Velocity has no DerivativeOnMeasurement: remove it">(!Has<Tag::Velocity> || !Has<Tag::DerivativeOnMeasurement>);
		Require<"PID: Velocity has no CyclicInput: remove it">(!Has<Tag::Velocity> || !Has<Tag::CyclicInput>);
		Require<"PID: Velocity has no SetpointWeights: remove it">(!Has<Tag::Velocity> || !Has<Tag::SetpointWeights>);

		return true;
	}


	// Each module, given once. A second call of a module is refused in the call itself.
	template<std::floating_point F>
	constexpr Builder<Type, ScheduleT, Tags..., Tag::Proportional> Proportional(F value) const {
		Require<"PID: GainSchedule replaces Proportional: remove the Proportional call">(!Has<Tag::GainSchedule>);
		Require<"PID: Proportional is given twice">(!Has<Tag::Proportional>);
		Require<"PID: Proportional gain is beyond the range of the number type">(FitsType<Type>(value));
		Settings<Type> next = settings;
		next.proportional = RealFrom<Type>(value);
		return Builder<Type, ScheduleT, Tags..., Tag::Proportional>(next, schedule);
	}


	template<std::floating_point F>
	constexpr Builder<Type, ScheduleT, Tags..., Tag::Integral> Integral(F value) const {
		Require<"PID: GainSchedule replaces Integral: remove the Integral call">(!Has<Tag::GainSchedule>);
		Require<"PID: Integral is given twice">(!Has<Tag::Integral>);
		Require<"PID: Integral gain is beyond the range of the number type">(FitsType<Type>(value));
		Settings<Type> next = settings;
		next.integral = RealFrom<Type>(value);
		next.integralReal = static_cast<SetupReal<Type>>(value);
		return Builder<Type, ScheduleT, Tags..., Tag::Integral>(next, schedule);
	}


	template<std::floating_point F>
	constexpr Builder<Type, ScheduleT, Tags..., Tag::Derivative> Derivative(F value) const {
		Require<"PID: GainSchedule replaces Derivative: remove the Derivative call">(!Has<Tag::GainSchedule>);
		Require<"PID: Derivative is given twice">(!Has<Tag::Derivative>);
		Require<"PID: Derivative gain is beyond the range of the number type">(FitsType<Type>(value));
		Settings<Type> next = settings;
		next.derivative = RealFrom<Type>(value);
		next.derivativeReal = static_cast<SetupReal<Type>>(value);
		return Builder<Type, ScheduleT, Tags..., Tag::Derivative>(next, schedule);
	}


	// The derivative filter corner N in 1/s: D = N (Kd e - LPF(Kd e)), a first-order filter of time constant 1/N.
	template<std::floating_point F>
	constexpr Builder<Type, ScheduleT, Tags..., Tag::DerivativeFilter> DerivativeFilter(F frequency) const {
		Require<"PID: DerivativeFilter is given twice">(!Has<Tag::DerivativeFilter>);
		Require<"PID: DerivativeFilter needs a positive corner frequency">(frequency > 0.0f);
		Require<"PID: DerivativeFilter corner is beyond the range of the number type">(FitsType<Type>(frequency));
		Settings<Type> next = settings;
		next.filterFrequency = RealFrom<Type>(frequency);
		return Builder<Type, ScheduleT, Tags..., Tag::DerivativeFilter>(next, schedule);
	}


	constexpr Builder<Type, ScheduleT, Tags..., Tag::DerivativeOnMeasurement> DerivativeOnMeasurement() const {
		Require<"PID: DerivativeOnMeasurement is given twice">(!Has<Tag::DerivativeOnMeasurement>);
		return Builder<Type, ScheduleT, Tags..., Tag::DerivativeOnMeasurement>(settings, schedule);
	}


	// The set-point weights b (proportional) and c (derivative): P = Kp (b r - y), D from c r - y.
	template<std::floating_point F>
	constexpr Builder<Type, ScheduleT, Tags..., Tag::SetpointWeights> SetpointWeights(F proportional, F derivative) const {
		Require<"PID: SetpointWeights is given twice">(!Has<Tag::SetpointWeights>);
		Require<"PID: SetpointWeights value is beyond the range of the number type">(
			FitsType<Type>(proportional) && FitsType<Type>(derivative));
		Settings<Type> next = settings;
		next.setpointProportional = RealFrom<Type>(proportional);
		next.setpointDerivative = RealFrom<Type>(derivative);
		return Builder<Type, ScheduleT, Tags..., Tag::SetpointWeights>(next, schedule);
	}


	constexpr Builder<Type, ScheduleT, Tags..., Tag::Feedforward> Feedforward() const {
		Require<"PID: Feedforward is given twice">(!Has<Tag::Feedforward>);
		return Builder<Type, ScheduleT, Tags..., Tag::Feedforward>(settings, schedule);
	}


	// The error is feedback minus reference: the output sign is flipped for a plant with a reversed gain.
	constexpr Builder<Type, ScheduleT, Tags..., Tag::Inverted> Inverted() const {
		Require<"PID: Inverted is given twice">(!Has<Tag::Inverted>);
		return Builder<Type, ScheduleT, Tags..., Tag::Inverted>(settings, schedule);
	}


	template<std::floating_point F>
	constexpr Builder<Type, ScheduleT, Tags..., Tag::OutputLimits> OutputLimits(F minimum, F maximum) const {
		Require<"PID: OutputLimits is given twice">(!Has<Tag::OutputLimits>);
		Require<"PID: OutputLimits minimum is above its maximum">(minimum <= maximum);
		Require<"PID: OutputLimits bound is beyond the range of the number type">(FitsType<Type>(minimum) && FitsType<Type>(maximum));
		Settings<Type> next = settings;
		next.outputMin = RealFrom<Type>(minimum);
		next.outputMax = RealFrom<Type>(maximum);
		return Builder<Type, ScheduleT, Tags..., Tag::OutputLimits>(next, schedule);
	}


	// The output moves at most rate units per second toward the saturated output.
	template<std::floating_point F>
	constexpr Builder<Type, ScheduleT, Tags..., Tag::OutputRateLimit> OutputRateLimit(F rate) const {
		Require<"PID: OutputRateLimit is given twice">(!Has<Tag::OutputRateLimit>);
		Require<"PID: OutputRateLimit needs a positive rate">(rate > 0.0f);
		Require<"PID: OutputRateLimit rate is beyond the range of the number type">(FitsType<Type>(rate));
		Settings<Type> next = settings;
		next.rateLimit = RealFrom<Type>(rate);
		return Builder<Type, ScheduleT, Tags..., Tag::OutputRateLimit>(next, schedule);
	}


	template<std::floating_point F>
	constexpr Builder<Type, ScheduleT, Tags..., Tag::IntegratorLimits> IntegratorLimits(F minimum, F maximum) const {
		Require<"PID: IntegratorLimits is given twice">(!Has<Tag::IntegratorLimits>);
		Require<"PID: IntegratorLimits minimum is above its maximum">(minimum <= maximum);
		Require<"PID: IntegratorLimits bound is beyond the range of the number type">(FitsType<Type>(minimum) && FitsType<Type>(maximum));
		Settings<Type> next = settings;
		next.integratorMin = RealFrom<Type>(minimum);
		next.integratorMax = RealFrom<Type>(maximum);
		return Builder<Type, ScheduleT, Tags..., Tag::IntegratorLimits>(next, schedule);
	}


	// The integrator stops while the output is saturated in the direction of the error.
	constexpr Builder<Type, ScheduleT, Tags..., Tag::ConditionalIntegration> ConditionalIntegration() const {
		Require<"PID: ConditionalIntegration is given twice">(!Has<Tag::ConditionalIntegration>);
		return Builder<Type, ScheduleT, Tags..., Tag::ConditionalIntegration>(settings, schedule);
	}


	// The integrator adds Kb times the saturation excess of the step. The discrete pole is 1 - Kb Ts: the integrator is stable for
	// 0 < Kb Ts < 2 and does not oscillate for Kb Ts <= 1. A fixed rate checks the bound here; a variable rate checks it when the gain is
	// set (SetBackCalculation).
	template<std::floating_point F>
	constexpr Builder<Type, ScheduleT, Tags..., Tag::BackCalculation> BackCalculation(F gain) const {
		Require<"PID: BackCalculation is given twice">(!Has<Tag::BackCalculation>);
		Require<"PID: BackCalculation needs a gain above zero">(gain > 0.0f);
		Require<"PID: BackCalculation gain is beyond the range of the number type">(FitsType<Type>(gain));
		Settings<Type> next = settings;
		next.backCalculation = RealFrom<Type>(gain);
		return Builder<Type, ScheduleT, Tags..., Tag::BackCalculation>(next, schedule);
	}


	// The output can be held at a value set at run time (SetTracking): bumpless transfer.
	constexpr Builder<Type, ScheduleT, Tags..., Tag::Tracking> Tracking() const {
		Require<"PID: Tracking is given twice">(!Has<Tag::Tracking>);
		return Builder<Type, ScheduleT, Tags..., Tag::Tracking>(settings, schedule);
	}


	// A cyclic input with the range [minimum, maximum). The error is wrapped into half a cycle on either side.
	template<std::floating_point F>
	constexpr Builder<Type, ScheduleT, Tags..., Tag::CyclicInput> CyclicInput(F minimum, F maximum) const {
		Require<"PID: CyclicInput is given twice">(!Has<Tag::CyclicInput>);
		Require<"PID: CyclicInput needs minimum below maximum">(minimum < maximum);
		double lowest = static_cast<double>(minimum < F(0) ? -minimum : minimum);
		double highest = static_cast<double>(maximum < F(0) ? -maximum : maximum);
		Require<"PID: CyclicInput range is beyond the range of the number type">(
			lowest <= NumberRange<Type>::maxAbs && highest <= NumberRange<Type>::maxAbs);
		// The wrap takes the span of the range, and a dead zone shifts its path by one span: the span and twice the span must fit.
		double span = static_cast<double>(maximum) - static_cast<double>(minimum);
		Require<"PID: CyclicInput span is beyond the range of the number type">(span <= NumberRange<Type>::maxAbs);
		Require<"PID: CyclicInput doubled span is beyond the range of the number type">(2.0 * span <= NumberRange<Type>::maxAbs);
		Settings<Type> next = settings;
		next.cycleMin = RealFrom<Type>(minimum);
		next.cycleMax = RealFrom<Type>(maximum);
		return Builder<Type, ScheduleT, Tags..., Tag::CyclicInput>(next, schedule);
	}


	// A dead zone inside the cyclic range: a reference in [start, end] moves to the nearer edge, and the error path is chosen so that
	// it does not cross the zone.
	template<std::floating_point F>
	constexpr Builder<Type, ScheduleT, Tags..., Tag::DeadZone> DeadZone(F start, F end) const {
		Require<"PID: DeadZone is given twice">(!Has<Tag::DeadZone>);
		Require<"PID: DeadZone start must be below its end">(start < end);
		Require<"PID: DeadZone bound is beyond the range of the number type">(FitsType<Type>(start) && FitsType<Type>(end));
		Settings<Type> next = settings;
		next.zoneStart = RealFrom<Type>(start);
		next.zoneEnd = RealFrom<Type>(end);
		return Builder<Type, ScheduleT, Tags..., Tag::DeadZone>(next, schedule);
	}


	// The other dead zone form: a reference below the zone is held at start, one above it at end, and the error is not wrapped.
	template<std::floating_point F>
	constexpr Builder<Type, ScheduleT, Tags..., Tag::DeadZoneClamped> DeadZoneClamped(F start, F end) const {
		Require<"PID: DeadZoneClamped is given twice">(!Has<Tag::DeadZoneClamped>);
		Require<"PID: DeadZoneClamped start must be below its end">(start < end);
		Require<"PID: DeadZoneClamped bound is beyond the range of the number type">(FitsType<Type>(start) && FitsType<Type>(end));
		Settings<Type> next = settings;
		next.zoneStart = RealFrom<Type>(start);
		next.zoneEnd = RealFrom<Type>(end);
		return Builder<Type, ScheduleT, Tags..., Tag::DeadZoneClamped>(next, schedule);
	}


	// The error stays in [minimum, maximum] for seconds: the settled handler runs once, and again after the error leaves the band.
	template<std::floating_point F>
	constexpr Builder<Type, ScheduleT, Tags..., Tag::Settled> Settled(F minimum, F maximum, F seconds) const {
		Require<"PID: Settled is given twice">(!Has<Tag::Settled>);
		Require<"PID: Settled minimum is above its maximum">(minimum <= maximum);
		Require<"PID: Settled needs a time of zero or more">(seconds >= 0.0f);
		Require<"PID: Settled band is beyond the range of the number type">(FitsType<Type>(minimum) && FitsType<Type>(maximum));
		Require<"PID: Settled time is beyond the range of the number type">(FitsType<Type>(seconds));
		Settings<Type> next = settings;
		next.settledMin = RealFrom<Type>(minimum);
		next.settledMax = RealFrom<Type>(maximum);
		next.settledSeconds = RealFrom<Type>(seconds);
		return Builder<Type, ScheduleT, Tags..., Tag::Settled>(next, schedule);
	}


	// The error stays outside [minimum, maximum] for seconds: the unsettled handler runs once.
	template<std::floating_point F>
	constexpr Builder<Type, ScheduleT, Tags..., Tag::Unsettled> Unsettled(F minimum, F maximum, F seconds) const {
		Require<"PID: Unsettled is given twice">(!Has<Tag::Unsettled>);
		Require<"PID: Unsettled minimum is above its maximum">(minimum <= maximum);
		Require<"PID: Unsettled needs a time of zero or more">(seconds >= 0.0f);
		Require<"PID: Unsettled band is beyond the range of the number type">(FitsType<Type>(minimum) && FitsType<Type>(maximum));
		Require<"PID: Unsettled time is beyond the range of the number type">(FitsType<Type>(seconds));
		Settings<Type> next = settings;
		next.unsettledMin = RealFrom<Type>(minimum);
		next.unsettledMax = RealFrom<Type>(maximum);
		next.unsettledSeconds = RealFrom<Type>(seconds);
		return Builder<Type, ScheduleT, Tags..., Tag::Unsettled>(next, schedule);
	}


	// The gains are read from the table at the schedule value (SetScheduleValue), interpolated between the rows. The table gives the
	// proportional, integral and derivative gains, so the three terms are in the builder and no constant gain is.
	template<std::floating_point F, std::size_t Rows>
	constexpr Builder<Type, Table<Type, Rows>, Tags..., Tag::GainSchedule, Tag::Proportional, Tag::Integral, Tag::Derivative> GainSchedule(
		Table<F, Rows> table) const {
		Require<"PID: GainSchedule is given twice">(!Has<Tag::GainSchedule>);
		Require<"PID: GainSchedule replaces Proportional: remove the Proportional call">(!Has<Tag::Proportional>);
		Require<"PID: GainSchedule replaces Integral: remove the Integral call">(!Has<Tag::Integral>);
		Require<"PID: GainSchedule replaces Derivative: remove the Derivative call">(!Has<Tag::Derivative>);
		Require<"PID: GainSchedule needs at least one row">(Rows > 0);
		Table<Type, Rows> converted;
		for (std::size_t row = 0; row < Rows; ++row) {
			Require<"PID: GainSchedule value is beyond the range of the number type">(
				FitsType<Type>(table.rows[row].x) && FitsType<Type>(table.rows[row].proportional) &&
				FitsType<Type>(table.rows[row].integral) && FitsType<Type>(table.rows[row].derivative));
			if (row > 0) {
				Require<"PID: GainSchedule rows must rise in their first column">(table.rows[row - 1].x < table.rows[row].x);
			}
			converted.rows[row].x = RealFrom<Type>(table.rows[row].x);
			converted.rows[row].proportional = RealFrom<Type>(table.rows[row].proportional);
			converted.rows[row].integral = RealFrom<Type>(table.rows[row].integral);
			converted.rows[row].derivative = RealFrom<Type>(table.rows[row].derivative);
		}
		Settings<Type> next = settings;
		next.scheduleValue = converted.rows[0].x;
		return Builder<Type, Table<Type, Rows>, Tags..., Tag::GainSchedule, Tag::Proportional, Tag::Integral, Tag::Derivative>(
			next, converted);
	}


	// The sampling rate of the loop, in hertz.
	constexpr Builder<Type, ScheduleT, Tags..., Tag::FixedRate> FixedRate(uint32 hertz) const {
		Require<"PID: FixedRate is given twice">(!Has<Tag::FixedRate>);
		Require<"PID: FixedRate needs a rate above zero">(hertz > 0);
		Settings<Type> next = settings;
		next.frequency = hertz;
		return Builder<Type, ScheduleT, Tags..., Tag::FixedRate>(next, schedule);
	}


	// The sampling rate is set at run time (SetSamplingFrequency). A rate of zero is refused: a loop stops with Freezable.
	constexpr Builder<Type, ScheduleT, Tags..., Tag::VariableRate> VariableRate() const {
		Require<"PID: VariableRate is given twice">(!Has<Tag::VariableRate>);
		return Builder<Type, ScheduleT, Tags..., Tag::VariableRate>(settings, schedule);
	}


	// The controller can be frozen (SetFrozen): the output is held and the state does not change.
	constexpr Builder<Type, ScheduleT, Tags..., Tag::Freezable> Freezable() const {
		Require<"PID: Freezable is given twice">(!Has<Tag::Freezable>);
		return Builder<Type, ScheduleT, Tags..., Tag::Freezable>(settings, schedule);
	}


	// The last error is kept for GetLastError.
	constexpr Builder<Type, ScheduleT, Tags..., Tag::TrackError> TrackError() const {
		Require<"PID: TrackError is given twice">(!Has<Tag::TrackError>);
		return Builder<Type, ScheduleT, Tags..., Tag::TrackError>(settings, schedule);
	}


	// The incremental form: the output changes by a sum of the error terms each step. It has no integrator of its own.
	constexpr Builder<Type, ScheduleT, Tags..., Tag::Velocity> Velocity() const {
		Require<"PID: Velocity is given twice">(!Has<Tag::Velocity>);
		return Builder<Type, ScheduleT, Tags..., Tag::Velocity>(settings, schedule);
	}
};


}
