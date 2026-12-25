#pragma once
#include <Utilities/CompileTime/BuilderFunction.h>
#include <Utilities/CompileTime/Require.h>
#include <Utilities/Math/ConstexprMath.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/IQMath/IQExp.h>
#include <Utilities/Math/NumberRange.h>
#include <Utilities/Math/Setters.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <type_traits>


// A radial-basis-function network: a value that is the sum of weighted Gaussian basis functions on a grid of centres. The grid has one
// axis (a scalar input) or two axes (a tensor grid, one centre per pair). The output is a feedforward value, for example the value that
// PID::Controller takes through SetFeedforward.
//
// The basis function of a centre c with width s is exp(-(x - c)^2 / (2 s^2)). The centres of an axis are low + i (high - low) / (n - 1)
// for i = 0 to n - 1, and the width is the spacing of the axis unless Width gives it. The output is sum_i w_i phi_i(x), and a two-dimensional
// basis function is the product of the two axes' basis functions. The input is clamped to the interval of the grid before the basis
// functions are evaluated, so an input beyond the grid has the output of the nearest edge.
//
// The learning law (derived, not cited). Let the output be f(x) = w^T phi(x) and let the error e be the amount the output should add. The
// cost J = e^2 / 2 has the gradient dJ/dw = -e phi, so the descent step is w <- w + gamma e phi. The sampled form, with the sampling time
// Ts = 1 / hertz, is w_i(k+1) = w_i(k) + Ts gamma phi_i(x_k) e_k. In the feedback-error arrangement the error is the feedback term of
// the controller: the feedback has to supply what the feedforward does not, so a positive feedback term means the feedforward is too
// small and the weights grow. The weight recursion of one update at a fixed input is e' = e (1 - Ts gamma sum_i phi_i^2), which keeps
// the error from growing when 0 < Ts gamma sum_i phi_i^2 < 2. Since 0 < phi_i <= 1, the condition holds when Ts gamma N < 2 (N the number
// of centres). The builder checks this on the finished builder, and SetLearningRate refuses a gain that breaks it.
//
// WeightBound is a modelling rule: each weight is clamped to [-W, W] after each learning step, and a weight set by SetWeight must lie in
// the same interval. The clamp keeps the output within N W, and the caller chooses W. It is not a saturation of an intermediate value.
//
// The number type is float, double or IQ<Q>. An IQ network needs WeightBound: the output of an IQ network is bounded by N W, and the
// builder refuses an output bound that does not fit the type. The learning step Ts gamma is kept in the setup type (float for float and
// IQ, double for double), and the weight update is computed in that type and rounded to the number type once, with the clamp applied
// before the rounding. An IQ weight is updated in 64-bit raw units and rounded once, so a step below one LSB is kept at any weight.
// The exponential of an IQ network is exp(IQ) (IQExp.h), and the basis argument d^2 / (2 s^2) must fit the number type at its largest
// distance.
//
// The builder is a chain of module calls, as PID::Builder is. The number type is given once, here. A module that is not chosen has no
// code and no field in the image. Every message starts with "Learning: ", except the deferred module, which names the reason it is refused.
//
// The state is not atomic. Update, Learn, Reset, SetFrozen and the setters share the state of the network, so the caller runs them in one
// context, or serializes them: an interrupt that calls Learn while a thread calls SetWeightBound can see the old bound for some weights
// and the new bound for others (the wiki page states the same contract).
namespace Learning {


// The modules. Each is a type, so the set of a builder is a list of types.
namespace Tag {


struct Centres {};
struct Width {};
struct Weights {};
struct Learning {};
struct FixedRate {};
struct WeightBound {};
struct Freezable {};


}


// The member of a configuration that is not chosen. It has no size in the image of a class that holds it ([[no_unique_address]]). Each
// slot has its own type: two empty members of one type must have distinct addresses, so they would add bytes.
template<int Slot>
struct Absent {};


// The constants of a builder. A value a module does not give keeps its default. A width of zero means the spacing of each axis, which
// is never a width that a module gives (Width refuses zero). The second axis has no count when the grid is one-dimensional. The learning
// gain is kept in the setup type, so a gain of an IQ network is not quantized before the step is formed.
template<typename Type>
struct Settings {
	Type lowX = Type(0);
	Type highX = Type(0);
	Type lowY = Type(0);
	Type highY = Type(0);
	Type width = Type(0);
	Type weight = Type(0);
	SetupReal<Type> gain = SetupReal<Type>(0);
	Type weightBound = Type(0);
	uint32 countX = 0;
	uint32 countY = 0;
	uint32 hertz = 0;
};


// A value of the number type as a double. An IQ value is its raw value divided by 2^Q, which is exact.
template<typename Type>
constexpr double AsDouble(Type value) {
	if constexpr (IQType<Type>) {
		return static_cast<double>(value.raw) / static_cast<double>(Type::one);
	} else {
		return static_cast<double>(value);
	}
}


// True when the basis argument of an axis fits the number type: the largest distance of the axis, its span, squared and times the
// inverse 1 / (2 s^2), so that no intermediate of d^2 inverse saturates. The span is the largest distance, since the input is clamped to
// the grid and each centre is on it.
template<typename Type>
constexpr bool ArgumentFits(double span, double inverse) {
	double limit = NumberRange<Type>::maxAbs;
	return span * span < limit && span * span * inverse < limit;
}


// A chain of module calls. The methods of a module return the builder with that module added. The number type is given once, here; a
// floating-point argument of a method is converted to Type.
template<typename Type, typename... Tags>
class RadialBasisBuilder {
public:
	static_assert(std::floating_point<Type> || IQType<Type>, "Learning: the number type is float, double or IQ");
	static_assert(NumberRange<Type>::maxAbs > 0.0, "Learning: the number type has no range");

	using ValueType = Type;


	// True when the builder holds the module.
	template<typename Module>
	static constexpr bool Has = (std::is_same_v<Module, Tags> || ...);


	Settings<Type> settings;


	constexpr RadialBasisBuilder() = default;


	constexpr RadialBasisBuilder(Settings<Type> values) : settings(values) {
	}


	// A one-dimensional grid of count centres from low to high, both inclusive.
	template<std::floating_point F>
	constexpr RadialBasisBuilder<Type, Tags..., Tag::Centres> Centres(uint32 count, F low, F high) const {
		Require<"Learning: Centres is given once">(!Has<Tag::Centres>);
		Require<"Learning: the centres are not two or more">(count >= 2);
		Require<"Learning: a centre is not finite">(std::isfinite(low) && std::isfinite(high));
		Require<"Learning: a centre does not fit the number type">(Setters::ValueFits<Type>(low) && Setters::ValueFits<Type>(high));
		Require<"Learning: the high centre is not above the low centre">(high > low);

		Settings<Type> next = settings;
		next.lowX = RealFrom<Type>(static_cast<SetupReal<Type>>(low));
		next.highX = RealFrom<Type>(static_cast<SetupReal<Type>>(high));
		next.countX = count;
		next.countY = 0;
		return RadialBasisBuilder<Type, Tags..., Tag::Centres>(next);
	}


	// A two-dimensional grid of countX by countY centres: the first axis from lowX to highX, the second from lowY to highY.
	template<std::floating_point F>
	constexpr RadialBasisBuilder<Type, Tags..., Tag::Centres> Centres(uint32 countX, uint32 countY, F lowX, F highX, F lowY, F highY) const {
		Require<"Learning: Centres is given once">(!Has<Tag::Centres>);
		Require<"Learning: the centres are not two or more">(countX >= 2 && countY >= 2);
		Require<"Learning: a centre is not finite">(std::isfinite(lowX) && std::isfinite(highX) && std::isfinite(lowY) && std::isfinite(highY));
		Require<"Learning: a centre does not fit the number type">(
			Setters::ValueFits<Type>(lowX) && Setters::ValueFits<Type>(highX) && Setters::ValueFits<Type>(lowY) && Setters::ValueFits<Type>(highY));
		Require<"Learning: the high centre is not above the low centre">(highX > lowX && highY > lowY);
		Require<"Learning: the number of centres does not fit a 32-bit index">(static_cast<uint64>(countX) * countY <= 0xFFFFFFFFull);

		Settings<Type> next = settings;
		next.lowX = RealFrom<Type>(static_cast<SetupReal<Type>>(lowX));
		next.highX = RealFrom<Type>(static_cast<SetupReal<Type>>(highX));
		next.lowY = RealFrom<Type>(static_cast<SetupReal<Type>>(lowY));
		next.highY = RealFrom<Type>(static_cast<SetupReal<Type>>(highY));
		next.countX = countX;
		next.countY = countY;
		return RadialBasisBuilder<Type, Tags..., Tag::Centres>(next);
	}


	// The width of every basis function, in the units of the input. Without it the width of each axis is its spacing.
	template<std::floating_point F>
	constexpr RadialBasisBuilder<Type, Tags..., Tag::Width> Width(F value) const {
		Require<"Learning: Width is given once">(!Has<Tag::Width>);
		Require<"Learning: the width is not finite">(std::isfinite(value));
		Require<"Learning: the width does not fit the number type">(Setters::ValueFits<Type>(value));
		Require<"Learning: the width is not above zero">(value > F(0));

		Settings<Type> next = settings;
		next.width = RealFrom<Type>(static_cast<SetupReal<Type>>(value));
		return RadialBasisBuilder<Type, Tags..., Tag::Width>(next);
	}


	// The initial value of every weight.
	template<std::floating_point F>
	constexpr RadialBasisBuilder<Type, Tags..., Tag::Weights> Weights(F value) const {
		Require<"Learning: Weights is given once">(!Has<Tag::Weights>);
		Require<"Learning: the initial weight is not finite">(std::isfinite(value));
		Require<"Learning: the initial weight does not fit the number type">(Setters::ValueFits<Type>(value));

		Settings<Type> next = settings;
		next.weight = RealFrom<Type>(static_cast<SetupReal<Type>>(value));
		return RadialBasisBuilder<Type, Tags..., Tag::Weights>(next);
	}


	// The learning law: each tick the weights move by the feedback-error step (see the header). The gain is gamma; the step is Ts gamma
	// with Ts = 1 / hertz from FixedRate. A zero gain learns nothing. The gain is kept in the setup type.
	template<std::floating_point F>
	constexpr RadialBasisBuilder<Type, Tags..., Tag::Learning> Learning(F gain) const {
		Require<"Learning: Learning is given once">(!Has<Tag::Learning>);
		Require<"Learning: the learning gain is not finite">(std::isfinite(gain));
		Require<"Learning: the learning gain is below zero">(gain >= F(0));

		Settings<Type> next = settings;
		next.gain = static_cast<SetupReal<Type>>(gain);
		return RadialBasisBuilder<Type, Tags..., Tag::Learning>(next);
	}


	// The sampling rate of the learning step, in hertz. Learning needs it.
	constexpr RadialBasisBuilder<Type, Tags..., Tag::FixedRate> FixedRate(uint32 hertz) const {
		Require<"Learning: FixedRate is given once">(!Has<Tag::FixedRate>);
		Require<"Learning: the rate is not above zero">(hertz > 0);

		Settings<Type> next = settings;
		next.hertz = hertz;
		return RadialBasisBuilder<Type, Tags..., Tag::FixedRate>(next);
	}


	// The sigma modification (a leak term of the learning law) is deferred: its source is not read yet, so the builder refuses it. The
	// condition depends on F, so it is evaluated when the method is instantiated, and it is never true.
	template<std::floating_point F>
	constexpr RadialBasisBuilder<Type, Tags...> SigmaModification(F) const {
		Require<"RBF: the sigma modification is deferred">(!std::is_same_v<F, F>);
		return *this;
	}


	// Each weight is clamped to [-value, value] after each learning step and when it is set. Its value is a modelling rule of the caller.
	template<std::floating_point F>
	constexpr RadialBasisBuilder<Type, Tags..., Tag::WeightBound> WeightBound(F value) const {
		Require<"Learning: WeightBound is given once">(!Has<Tag::WeightBound>);
		Require<"Learning: the weight bound is not finite">(std::isfinite(value));
		Require<"Learning: the weight bound does not fit the number type">(Setters::ValueFits<Type>(value));
		Require<"Learning: the weight bound is not above zero">(value > F(0));

		Settings<Type> next = settings;
		next.weightBound = RealFrom<Type>(static_cast<SetupReal<Type>>(value));
		return RadialBasisBuilder<Type, Tags..., Tag::WeightBound>(next);
	}


	// The freeze flag: while the network is frozen, Learn keeps the weights. Needs Learning (checked on the network).
	constexpr RadialBasisBuilder<Type, Tags..., Tag::Freezable> Freezable() const {
		Require<"Learning: Freezable is given once">(!Has<Tag::Freezable>);

		return RadialBasisBuilder<Type, Tags..., Tag::Freezable>(settings);
	}
};


// The network that the builder Make configures. Its weights are the state; the output is the value computed by the last Update.
template<auto Make>
requires BuilderFunction<Make>
class RadialBasisNetwork {
public:
	using Config = decltype(Make());
	using ValueType = typename Config::ValueType;


	template<typename Module>
	static constexpr bool Has = Config::template Has<Module>;


	static_assert(Has<Tag::Centres>, "Learning: Centres is missing from the builder");
	static_assert(!Has<Tag::Freezable> || Has<Tag::Learning>, "Learning: Freezable needs Learning");
	static_assert(!Has<Tag::Learning> || Has<Tag::FixedRate>, "Learning: FixedRate is required with Learning");
	static_assert(!IQType<ValueType> || Has<Tag::WeightBound>, "Learning: an IQ network needs WeightBound");


private:
	static constexpr Settings<ValueType> config = Make().settings;
	static constexpr bool twoDimensional = config.countY > 0;
	static constexpr bool learns = Has<Tag::Learning>;
	static constexpr bool freezable = Has<Tag::Freezable>;
	static constexpr bool bounded = Has<Tag::WeightBound>;
	static constexpr uint32 countX = config.countX;
	static constexpr uint32 countY = twoDimensional ? config.countY : 1;
	static constexpr uint32 count = countX * countY;
	// The geometry is computed in double from the builder's values, so that no intermediate saturates (IQ) or overflows (float) before
	// it is checked. Only the checked values are converted to the number type.
	static constexpr double spanXd = AsDouble(config.highX) - AsDouble(config.lowX);
	static constexpr double spanYd = twoDimensional ? AsDouble(config.highY) - AsDouble(config.lowY) : 0.0;
	static constexpr double spacingXd = spanXd / static_cast<double>(countX - 1);
	static constexpr double spacingYd = twoDimensional ? spanYd / static_cast<double>(countY - 1) : 0.0;
	static constexpr double widthXd = config.width > ValueType(0) ? AsDouble(config.width) : spacingXd;
	static constexpr double widthYd = config.width > ValueType(0) ? AsDouble(config.width) : spacingYd;
	// 1 / (2 s^2) of each axis: the basis function is exp(-d^2 inverse) with d the distance from the centre.
	static constexpr double inverseXd = 1.0 / (2.0 * widthXd * widthXd);
	static constexpr double inverseYd = twoDimensional ? 1.0 / (2.0 * widthYd * widthYd) : 0.0;
	static constexpr ValueType spacingX = RealFrom<ValueType>(static_cast<SetupReal<ValueType>>(spacingXd));
	static constexpr ValueType spacingY = RealFrom<ValueType>(static_cast<SetupReal<ValueType>>(spacingYd));
	static constexpr ValueType inverseX = RealFrom<ValueType>(static_cast<SetupReal<ValueType>>(inverseXd));
	static constexpr ValueType inverseY = RealFrom<ValueType>(static_cast<SetupReal<ValueType>>(inverseYd));
	// Ts = 1 / hertz and the step Ts gamma, in the real type of the setup (float for float and IQ, double for double).
	using Real = SetupReal<ValueType>;
	static constexpr Real samplingTime = learns && config.hertz > 0 ? Real(1) / static_cast<Real>(config.hertz) : Real(0);
	static constexpr Real stepGain = samplingTime * config.gain;
	static constexpr bool outputFits = static_cast<double>(count) * AsDouble(config.weightBound) <= NumberRange<ValueType>::maxAbs;

	static_assert(!learns || static_cast<double>(stepGain) < NumberRange<ValueType>::maxAbs,
		"Learning: the learning step Ts gamma does not fit the number type");
	static_assert(!learns || stepGain * static_cast<Real>(count) < Real(2), "Learning: the learning step Ts gamma N is not below 2");
	static_assert(!bounded || outputFits, "Learning: the output bound N W does not fit the number type");
	static_assert(!bounded || (config.weight <= config.weightBound && -config.weight <= config.weightBound),
		"Learning: the initial weight is above the weight bound");
	static_assert(inverseXd < NumberRange<ValueType>::maxAbs && inverseYd < NumberRange<ValueType>::maxAbs,
		"Learning: the inverse width 1 / (2 s^2) does not fit the number type");
	static_assert(ArgumentFits<ValueType>(spanXd, inverseXd) && ArgumentFits<ValueType>(spanYd, inverseYd),
		"Learning: the basis argument does not fit the number type");


	// The per-network state of the learning law: the step and the basis values of the last Update (the factors of the learning step).
	struct LearningState {
		Real step = Real(0);
		std::array<ValueType, count> basis{};
	};


	std::array<ValueType, count> weights{};
	ValueType output = ValueType(0);
	[[no_unique_address]] std::conditional_t<learns, LearningState, Absent<0>> learning;
	[[no_unique_address]] std::conditional_t<bounded, ValueType, Absent<1>> weightBound;
	[[no_unique_address]] std::conditional_t<freezable, Setters::FreezeState, Absent<2>> freeze;


public:
	constexpr RadialBasisNetwork() {
		weights.fill(config.weight);
		if constexpr (learns) {
			learning.step = stepGain;
		}
		if constexpr (bounded) {
			weightBound = config.weightBound;
		}
	}


	// The output at a one-dimensional input.
	constexpr void Update(ValueType x) requires (!twoDimensional) {
		ValueType clamped = std::clamp(x, config.lowX, config.highX);
		ValueType sum = ValueType(0);
		for (uint32 i = 0; i < countX; ++i) {
			ValueType phi = Basis(clamped, config.lowX + static_cast<ValueType>(i) * spacingX, inverseX);
			if constexpr (learns) {
				learning.basis[i] = phi;
			}
			sum += weights[i] * phi;
		}
		output = sum;
	}


	// The output at a two-dimensional input. The weight of the pair (i, j) is at index i * countY + j.
	constexpr void Update(ValueType x, ValueType y) requires twoDimensional {
		ValueType clampedX = std::clamp(x, config.lowX, config.highX);
		ValueType clampedY = std::clamp(y, config.lowY, config.highY);
		// The basis of each centre on the y axis is computed once per tick, not once per pair.
		std::array<ValueType, countY> basisYs{};
		for (uint32 j = 0; j < countY; ++j) {
			basisYs[j] = Basis(clampedY, config.lowY + static_cast<ValueType>(j) * spacingY, inverseY);
		}
		ValueType sum = ValueType(0);
		for (uint32 i = 0; i < countX; ++i) {
			ValueType basisX = Basis(clampedX, config.lowX + static_cast<ValueType>(i) * spacingX, inverseX);
			for (uint32 j = 0; j < countY; ++j) {
				ValueType phi = basisX * basisYs[j];
				if constexpr (learns) {
					learning.basis[i * countY + j] = phi;
				}
				sum += weights[i * countY + j] * phi;
			}
		}
		output = sum;
	}


	// The value of the last Update.
	constexpr ValueType Output() const {
		return output;
	}


	// The weight of one centre (the index of the grid, as SetWeight takes it), or zero beyond the grid.
	constexpr ValueType Weight(uint32 index) const {
		return index < count ? weights[index] : ValueType(0);
	}


	// Restores the configured initial weight of every weight (clamped to the weight bound, when there is one) and clears the output. The
	// gain, the rate, the weight bound and the freeze are kept.
	constexpr void Reset() {
		weights.fill(Bounded(config.weight));
		output = ValueType(0);
	}


	// One step of the learning law with the feedback-error signal e (the feedback term of the controller): each weight moves by
	// Ts gamma phi_i(x) e, where phi is the basis of the last Update, computed in the setup type. A frozen network keeps its weights. A
	// weight bound clamps the result before it is rounded to the number type. A non-finite signal is ignored, and so is a weight whose
	// step is not finite (a basis of a NaN input): the weights hold, so no NaN reaches the state.
	constexpr void Learn(ValueType signal) requires learns {
		if constexpr (freezable) {
			if (freeze.frozen) {
				return;
			}
		}
		Real factor = static_cast<Real>(signal);
		if (!std::isfinite(factor)) {
			return;
		}
		for (uint32 i = 0; i < count; ++i) {
			if constexpr (IQType<ValueType>) {
				// The step in raw units: step (raw of the basis) factor, since the basis is raw / 2^Q and the weight is raw / 2^Q.
				weights[i] = MovedIQ(weights[i], learning.step * static_cast<Real>(learning.basis[i].raw) * factor);
			} else {
				Real moved = static_cast<Real>(weights[i]) + learning.step * static_cast<Real>(learning.basis[i]) * factor;
				if (std::isfinite(moved)) {
					weights[i] = Clamped(moved);
				}
			}
		}
	}


	// Sets the learning gain, and so the step Ts gamma. A refused gain keeps the old step. invalidParameter for a gain that is not finite
	// or below zero, or a step with Ts gamma N at or above 2; outOfRange for a step Ts gamma that does not fit the number type. The gain
	// itself is kept in the setup type, so only the step is range-checked.
	template<typename F>
	requires (learns && Setters::SetterValue<F, ValueType>)
	constexpr ResultStatus SetLearningRate(F gain) {
		if constexpr (std::floating_point<F>) {
			if (!std::isfinite(gain) || gain < F(0)) {
				return ResultStatus::invalidParameter;
			}
		} else {
			if (gain < F(0)) {
				return ResultStatus::invalidParameter;
			}
		}
		Real step = samplingTime * static_cast<Real>(gain);
		if (!(static_cast<double>(step) < NumberRange<ValueType>::maxAbs)) {
			return ResultStatus::outOfRange;
		}
		if (step * static_cast<Real>(count) >= Real(2)) {
			return ResultStatus::invalidParameter;
		}
		learning.step = step;
		return ResultStatus::ok;
	}


	// Sets the weight bound. invalidParameter for a bound that is not finite or below zero; outOfRange for N W beyond the number type.
	// The weights already held are clamped to the new bound.
	template<typename F>
	requires (bounded && Setters::SetterValue<F, ValueType>)
	constexpr ResultStatus SetWeightBound(F value) {
		if constexpr (std::floating_point<F>) {
			if (!std::isfinite(value) || value < F(0)) {
				return ResultStatus::invalidParameter;
			}
		} else {
			if (value < F(0)) {
				return ResultStatus::invalidParameter;
			}
		}
		if (!Setters::ValueFits<ValueType>(value)) {
			return ResultStatus::outOfRange;
		}
		ValueType bound = Setters::ToNumber<ValueType>(value);
		if (static_cast<double>(count) * AsDouble(bound) > NumberRange<ValueType>::maxAbs) {
			return ResultStatus::outOfRange;
		}
		weightBound = bound;
		for (ValueType& weight : weights) {
			weight = Bounded(weight);
		}
		return ResultStatus::ok;
	}


	// Freezes or thaws the learning. A frozen network keeps its weights in Learn.
	constexpr void SetFrozen(bool value) requires freezable {
		freeze.frozen = value;
	}


	// Sets one weight. A refused value keeps the old one: invalidParameter for an index beyond the grid or a value that is not finite,
	// outOfRange for a value that does not fit the number type or, with a weight bound, a magnitude above the bound.
	template<typename F>
	requires Setters::SetterValue<F, ValueType>
	constexpr ResultStatus SetWeight(uint32 index, F value) {
		if (index >= count) {
			return ResultStatus::invalidParameter;
		}
		if constexpr (std::floating_point<F>) {
			if (!std::isfinite(value)) {
				return ResultStatus::invalidParameter;
			}
		}
		if (!Setters::ValueFits<ValueType>(value)) {
			return ResultStatus::outOfRange;
		}
		ValueType number = Setters::ToNumber<ValueType>(value);
		if (Bounded(number) != number) {
			return ResultStatus::outOfRange;
		}
		weights[index] = number;
		return ResultStatus::ok;
	}


private:
	// exp(-d^2 inverse) for the distance d = x - centre: the exponential of ConstexprMath for float and double (no library call at run
	// time), and exp(IQ) for an IQ network.
	static constexpr ValueType Basis(ValueType x, ValueType centre, ValueType inverse) {
		ValueType distance = x - centre;
		if constexpr (IQType<ValueType>) {
			return exp(-(distance * distance * inverse));
		} else {
			return ConstexprMath::Exponential(-(distance * distance * inverse));
		}
	}


	// The value clamped to the weight bound, when there is one.
	constexpr ValueType Bounded(ValueType value) const {
		if constexpr (bounded) {
			return std::clamp(value, -weightBound, weightBound);
		} else {
			return value;
		}
	}


	// The raw value of an IQ weight moved by rawDelta (a step in raw units, in the setup type), rounded once to the nearest raw value (ties
	// away from zero) and clamped to the raw value of the weight bound. The sum is in 64-bit raw units, so a step below one LSB is kept
	// at any weight. An IQ network has a weight bound (a static check), so the bound is set.
	constexpr ValueType MovedIQ(ValueType weight, Real rawDelta) const {
		Real limited = std::clamp(rawDelta, Real(-4294967296.0), Real(4294967296.0));
		int64 rounded = static_cast<int64>(limited < Real(0) ? limited - Real(0.5) : limited + Real(0.5));
		int64 sum = static_cast<int64>(weight.raw) + rounded;
		int64 bound = static_cast<int64>(weightBound.raw);
		return ValueType::FromRaw(static_cast<int32>(std::clamp(sum, -bound, bound)));
	}


	// A setup-type value clamped to the weight bound, when there is one, and rounded to the number type.
	constexpr ValueType Clamped(Real value) const {
		if constexpr (bounded) {
			Real bound = static_cast<Real>(weightBound);
			return RealFrom<ValueType>(std::clamp(value, -bound, bound));
		} else {
			return RealFrom<ValueType>(value);
		}
	}
};


}
