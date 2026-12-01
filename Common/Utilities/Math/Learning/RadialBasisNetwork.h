#pragma once
#include <Utilities/CompileTime/Require.h>
#include <Utilities/Math/ConstexprMath.h>
#include <Utilities/Math/IQMath/IQ.h>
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
// The builder is a chain of module calls, as PID::Builder is. The number type is given once, here. A module that is not chosen has no
// code and no field in the image. Every message starts with "Learning: ".
namespace Learning {


// The modules. Each is a type, so the set of a builder is a list of types.
namespace Tag {


struct Centres {};
struct Width {};
struct Weights {};


}


// The constants of a builder. A value a module does not give keeps its default. A width of zero means the spacing of each axis, which
// is never a width that a module gives (Width refuses zero). The second axis has no count when the grid is one-dimensional.
template<typename Type>
struct Settings {
	Type lowX = Type(0);
	Type highX = Type(0);
	Type lowY = Type(0);
	Type highY = Type(0);
	Type width = Type(0);
	Type weight = Type(0);
	uint32 countX = 0;
	uint32 countY = 0;
};


// True when a constant fits the number type: its magnitude is at most the largest magnitude of Type.
template<typename Type, std::floating_point F>
constexpr bool FitsType(F value) {
	F magnitude = value < F(0) ? -value : value;
	return static_cast<double>(magnitude) <= NumberRange<Type>::maxAbs;
}


// True when a value is a finite number. The builtin is constant-evaluated, so a constant NaN or infinity is refused at compile time.
template<std::floating_point F>
constexpr bool IsFiniteValue(F value) {
	return std::isfinite(value);
}


// A chain of module calls. The methods of a module return the builder with that module added. The number type is given once, here; a
// floating-point argument of a method is converted to Type.
template<typename Type, typename... Tags>
class RadialBasisBuilder {
public:
	static_assert(std::floating_point<Type>, "Learning: the number type is float or double");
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
		Require<"Learning: a centre is not finite">(IsFiniteValue(low) && IsFiniteValue(high));
		Require<"Learning: a centre does not fit the number type">(FitsType<Type>(low) && FitsType<Type>(high));
		Require<"Learning: the high centre is not above the low centre">(high > low);

		Settings<Type> next = settings;
		next.lowX = RealFrom<Type>(low);
		next.highX = RealFrom<Type>(high);
		next.countX = count;
		next.countY = 0;
		return RadialBasisBuilder<Type, Tags..., Tag::Centres>(next);
	}


	// A two-dimensional grid of countX by countY centres: the first axis from lowX to highX, the second from lowY to highY.
	template<std::floating_point F>
	constexpr RadialBasisBuilder<Type, Tags..., Tag::Centres> Centres(uint32 countX, uint32 countY, F lowX, F highX, F lowY, F highY) const {
		Require<"Learning: Centres is given once">(!Has<Tag::Centres>);
		Require<"Learning: the centres are not two or more">(countX >= 2 && countY >= 2);
		Require<"Learning: a centre is not finite">(IsFiniteValue(lowX) && IsFiniteValue(highX) && IsFiniteValue(lowY) && IsFiniteValue(highY));
		Require<"Learning: a centre does not fit the number type">(
			FitsType<Type>(lowX) && FitsType<Type>(highX) && FitsType<Type>(lowY) && FitsType<Type>(highY));
		Require<"Learning: the high centre is not above the low centre">(highX > lowX && highY > lowY);

		Settings<Type> next = settings;
		next.lowX = RealFrom<Type>(lowX);
		next.highX = RealFrom<Type>(highX);
		next.lowY = RealFrom<Type>(lowY);
		next.highY = RealFrom<Type>(highY);
		next.countX = countX;
		next.countY = countY;
		return RadialBasisBuilder<Type, Tags..., Tag::Centres>(next);
	}


	// The width of every basis function, in the units of the input. Without it the width of each axis is its spacing.
	template<std::floating_point F>
	constexpr RadialBasisBuilder<Type, Tags..., Tag::Width> Width(F value) const {
		Require<"Learning: Width is given once">(!Has<Tag::Width>);
		Require<"Learning: the width is not finite">(IsFiniteValue(value));
		Require<"Learning: the width does not fit the number type">(FitsType<Type>(value));
		Require<"Learning: the width is not above zero">(value > F(0));

		Settings<Type> next = settings;
		next.width = RealFrom<Type>(value);
		return RadialBasisBuilder<Type, Tags..., Tag::Width>(next);
	}


	// The initial value of every weight.
	template<std::floating_point F>
	constexpr RadialBasisBuilder<Type, Tags..., Tag::Weights> Weights(F value) const {
		Require<"Learning: Weights is given once">(!Has<Tag::Weights>);
		Require<"Learning: the initial weight is not finite">(IsFiniteValue(value));
		Require<"Learning: the initial weight does not fit the number type">(FitsType<Type>(value));

		Settings<Type> next = settings;
		next.weight = RealFrom<Type>(value);
		return RadialBasisBuilder<Type, Tags..., Tag::Weights>(next);
	}
};


// The network that the builder Make configures. Its weights are the state; the output is the value computed by the last Update.
template<auto (*Make)()>
class RadialBasisNetwork {
public:
	using Config = decltype(Make());
	using ValueType = typename Config::ValueType;


	template<typename Module>
	static constexpr bool Has = Config::template Has<Module>;


	static_assert(Has<Tag::Centres>, "Learning: Centres is missing from the builder");


private:
	static constexpr Settings<ValueType> config = Make().settings;
	static constexpr bool twoDimensional = config.countY > 0;
	static constexpr uint32 countX = config.countX;
	static constexpr uint32 countY = twoDimensional ? config.countY : 1;
	static constexpr uint32 count = countX * countY;
	static constexpr ValueType spacingX = (config.highX - config.lowX) / static_cast<ValueType>(countX - 1);
	static constexpr ValueType spacingY = twoDimensional ? (config.highY - config.lowY) / static_cast<ValueType>(countY - 1) : ValueType(0);
	static constexpr ValueType widthX = config.width > ValueType(0) ? config.width : spacingX;
	static constexpr ValueType widthY = config.width > ValueType(0) ? config.width : spacingY;
	// 1 / (2 s^2) of each axis: the basis function is exp(-d^2 * inverse) with d the distance from the centre.
	static constexpr ValueType inverseX = ValueType(1) / (ValueType(2) * widthX * widthX);
	static constexpr ValueType inverseY = twoDimensional ? ValueType(1) / (ValueType(2) * widthY * widthY) : ValueType(0);

	std::array<ValueType, count> weights{};
	ValueType output = ValueType(0);


public:
	constexpr RadialBasisNetwork() {
		weights.fill(config.weight);
	}


	// The output at a one-dimensional input.
	constexpr void Update(ValueType x) requires (!twoDimensional) {
		ValueType clamped = std::clamp(x, config.lowX, config.highX);
		ValueType sum = ValueType(0);
		for (uint32 i = 0; i < countX; ++i) {
			sum += weights[i] * Basis(clamped, config.lowX + static_cast<ValueType>(i) * spacingX, inverseX);
		}
		output = sum;
	}


	// The output at a two-dimensional input. The weight of the pair (i, j) is at index i * countY + j.
	constexpr void Update(ValueType x, ValueType y) requires twoDimensional {
		ValueType clampedX = std::clamp(x, config.lowX, config.highX);
		ValueType clampedY = std::clamp(y, config.lowY, config.highY);
		ValueType sum = ValueType(0);
		for (uint32 i = 0; i < countX; ++i) {
			ValueType basisX = Basis(clampedX, config.lowX + static_cast<ValueType>(i) * spacingX, inverseX);
			for (uint32 j = 0; j < countY; ++j) {
				ValueType basisY = Basis(clampedY, config.lowY + static_cast<ValueType>(j) * spacingY, inverseY);
				sum += weights[i * countY + j] * basisX * basisY;
			}
		}
		output = sum;
	}


	// The value of the last Update.
	constexpr ValueType Output() const {
		return output;
	}


	// Sets one weight. A refused value keeps the old one: invalidParameter for an index beyond the grid or a value that is not finite,
	// outOfRange for a value that does not fit the number type.
	template<typename F>
	requires Setters::SetterValue<F, ValueType>
	constexpr ResultStatus SetWeight(uint32 index, F value) {
		if (index >= count) {
			return ResultStatus::invalidParameter;
		}
		if (!IsFiniteValue(value)) {
			return ResultStatus::invalidParameter;
		}
		if (!Setters::ValueFits<ValueType>(value)) {
			return ResultStatus::outOfRange;
		}
		weights[index] = Setters::ToNumber<ValueType>(value);
		return ResultStatus::ok;
	}


private:
	// exp(-d^2 inverse) for the distance d = x - centre, with the exponential of ConstexprMath (no library call at run time).
	static constexpr ValueType Basis(ValueType x, ValueType centre, ValueType inverse) {
		ValueType distance = x - centre;
		return ConstexprMath::Exponential(-(distance * distance * inverse));
	}
};


}
