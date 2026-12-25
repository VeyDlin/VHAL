#pragma once
#include <Utilities/CompileTime/BuilderFunction.h>
#include <Utilities/Math/Control/ControlCommon.h>
#include <Utilities/Math/Control/Smith/SmithBuilder.h>
#include <Utilities/Math/Filter/Arithmetic.h>
#include <Utilities/Math/Filter/Discretize.h>
#include <Utilities/Math/Filter/FirstOrderSection.h>
#include <Utilities/Math/Signal/DelayLine.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <type_traits>


// Smith predictor: dead-time compensation around a PID controller. The nominal model Gm (K / (tau s + 1), with an optional integrator
// in series) runs without the delay, and a delay line of its output holds MaxDelay periods. With ym(k) the model output, ymd(k) the
// model output nominalDelay periods ago, and y(k) the measurement, the feedback of the controller is
//   yp(k) = ym(k) + (y(k) - ymd(k)),
// and the controller's output is the command u(k). The model is then advanced with u(k), and ym(k) is pushed into the delay line.
// When the nominal delay is the plant's delay and the model equals the plant, y(k) equals ymd(k), so the controller sees the
// undelayed output ym(k).
//
// The model is discretized with the trapezoid of one control period (Tustin with h = 1): the first-order section has the coefficients
//   b0 = b1 = K / (1 + 2 tau),  a1 = (1 - 2 tau) / (1 + 2 tau),
// and the integrator 1 / s has b0 = b1 = 1/2, a1 = -1. Its output at tick k is the output after the input of tick k - 1, so the model
// has one period of its own in front of the delay: the nominal delay is counted in periods from that output.
//
// PidController is a PID::Controller type, and Make is the builder of the nominal model. The tests are in .test/TestSmith.cpp.
namespace Control {


template<typename PidController, auto Make>
requires BuilderFunction<Make>
class SmithPredictor {
public:
	using Config = decltype(Make());
	using Type = typename Config::ValueType;


	template<typename Tag>
	static constexpr bool Has = Config::template Has<Tag>;


	static_assert(Has<SmithTag::FirstOrder>, "Smith: choose a nominal model: FirstOrder(gain, timeConstant)");
	static_assert(Has<SmithTag::MaxDelay>, "Smith: choose the buffer size with MaxDelay(steps)");
	static_assert(Has<SmithTag::NominalDelay>, "Smith: choose the nominal delay with NominalDelay(steps)");
	static_assert(!Has<SmithTag::Integrator> || Has<SmithTag::FirstOrder>, "Smith: Integrator needs FirstOrder");
	static_assert(!Has<SmithTag::NominalDelay> || Has<SmithTag::MaxDelay>, "Smith: NominalDelay needs MaxDelay");


private:
	static constexpr std::size_t maxDelay = Make().settings.maxDelay;
	static constexpr std::size_t initialDelay = Make().settings.nominalDelay;

	// The coefficients of the model's sections, from the trapezoid of one period (see the comment above).
	static constexpr Discretize::FirstOrderCoefficients<Type> lagCoefficients = Discretize::TustinFirstOrder<Type>(
		Make().settings.gain,
		Type(0),
		Type(1),
		Make().settings.timeConstant,
		Type(1) / Type(2));
	static constexpr Discretize::FirstOrderCoefficients<Type> integratorCoefficients = Discretize::TustinFirstOrder<Type>(
		Type(1),
		Type(0),
		Type(0),
		Type(1),
		Type(1) / Type(2));

	static_assert(FilterArithmetic::FitsCoefficient(lagCoefficients.b0) && FilterArithmetic::FitsCoefficient(lagCoefficients.b1) &&
		FilterArithmetic::FitsCoefficient(lagCoefficients.a1), "Smith: the model coefficients do not fit the number type");
	static_assert(maxDelay > 0 && initialDelay >= 1 && initialDelay <= maxDelay, "Smith: NominalDelay needs 1 to MaxDelay steps");

	PidController pid;
	FirstOrderSection<Type> lag;
	[[no_unique_address]] std::conditional_t<Has<SmithTag::Integrator>, FirstOrderSection<Type>, NoState> integrator;
	Signal::DelayLine<Type, maxDelay> delay;
	std::size_t nominalDelay = initialDelay;
	Type modelOutput = Type(0);


public:
	SmithPredictor() {
		static_cast<void>(lag.Set(lagCoefficients));
		if constexpr (Has<SmithTag::Integrator>) {
			static_cast<void>(integrator.Set(integratorCoefficients));
		}
	}


	SmithPredictor& SetReference(Type value) {
		pid.SetReference(value);
		return *this;
	}


	// Clears the model's state (the lag, the integrator and the model output), the delay line and the PID's state. The nominal delay, the
	// reference and the PID's gains are kept. A NaN in the model or the delay line is cleared here.
	void Reset() {
		pid.Reset();
		lag.Reset();
		if constexpr (Has<SmithTag::Integrator>) {
			integrator.Reset();
		}
		delay = Signal::DelayLine<Type, maxDelay>{};
		modelOutput = Type(0);
	}


	// The nominal delay in periods: from one to MaxDelay. Zero is an invalid parameter, and a value above MaxDelay is out of range.
	// A refused value leaves the delay as it was.
	ResultStatus SetNominalDelay(std::size_t steps) {
		if (steps == 0) {
			return ResultStatus::invalidParameter;
		}
		if (steps > maxDelay) {
			return ResultStatus::outOfRange;
		}

		nominalDelay = steps;
		return ResultStatus::ok;
	}


	// One step: the measurement is the plant output of the tick, and the result is the command. Returns the PID's output.
	Type Resolve(Type measurement) {
		const Type predicted = modelOutput;
		const Type delayed = delay.Delayed(nominalDelay);
		const Type feedback = predicted + (measurement - delayed);

		pid.SetFeedback(feedback).Resolve();
		const Type command = pid.Get();

		modelOutput = Advance(command);
		delay.Push(predicted);
		return command;
	}


private:
	Type Advance(Type input) {
		Type value = input;
		if constexpr (Has<SmithTag::Integrator>) {
			value = integrator.Process(value);
		}

		return lag.Process(value);
	}
};


}
