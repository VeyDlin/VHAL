#pragma once
#include <Utilities/Math/Control/StateSpace/StateSpaceBuilder.h>
#include <Utilities/Math/Matrix/Matrix.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <type_traits>


// The discrete state-space block of a configuration (StateSpaceBuilder). The system matrices are constants of the configuration, and
// the state is the block's only run-time value. The gains K and Nbar are run-time values of their modules, and they are declared only
// with those modules: a block without feedback has no Control(estimate) and no SetGains.
//
// Update(u) takes one step: the output y = C x + D u of the state before the step is returned, and then the state becomes A x + B u.
// With one input and one output, u and the output are scalars. Control forms the input from the reference and the estimate,
// u = Nbar r - K xhat.
namespace Control {


// The field of a gain whose module is not chosen: it has no value, and it takes no space.
struct NoGain {
};


// The initial value of a gain field: the configured matrix when the module is chosen, otherwise NoGain.
template<typename Field, typename Value>
constexpr Field InitialField(const Value& value) {
	if constexpr (std::is_same_v<Field, NoGain>) {
		return NoGain{};
	} else {
		return value;
	}
}


// True when every element of a matrix is finite. A NaN or an infinity is not equal to itself, so its difference with itself is not zero.
template<std::size_t R, std::size_t C, MatrixScalar T>
constexpr bool AllFinite(const Matrix<R, C, T>& value) {
	for (std::size_t index = 0; index < R * C; index++) {
		if (value.elements[index] - value.elements[index] != T(0)) {
			return false;
		}
	}

	return true;
}


template<auto (*Make)()>
class StateSpace {
public:
	using Config = decltype(Make());
	using Type = typename Config::ValueType;


	template<typename Module>
	static constexpr bool Has = Config::template Has<Module>;


	static constexpr bool hasFeedback = Has<StateSpaceTag::Feedback>;
	static constexpr bool hasReference = Has<StateSpaceTag::Reference>;


private:
	static_assert(Config::isSystem, "StateSpace: choose a system with System(A, B, C, D)");
	static_assert(Has<StateSpaceTag::FixedRate>, "StateSpace: choose the tick rate with FixedRate(hz)");


	static constexpr std::size_t N = Config::states;
	static constexpr std::size_t M = Config::inputs;
	static constexpr std::size_t P = Config::outputs;

	static constexpr StateSpaceSettings<Type, N, M, P> settings = Make().settings;
	static constexpr Matrix<N, N, Type> systemA = settings.a;
	static constexpr Matrix<N, M, Type> systemB = settings.b;
	static constexpr Matrix<P, N, Type> systemC = settings.c;
	static constexpr Matrix<P, M, Type> systemD = settings.d;

	using FeedbackField = std::conditional_t<hasFeedback, Matrix<M, N, Type>, NoGain>;
	using ReferenceField = std::conditional_t<hasReference, Matrix<M, P, Type>, NoGain>;


	ColumnVector<N, Type> state{};
	[[no_unique_address]] FeedbackField feedbackGain = InitialField<FeedbackField>(settings.feedback);
	[[no_unique_address]] ReferenceField referenceGain = InitialField<ReferenceField>(settings.reference);


public:
	// Clears the state to rest. The matrices and the gains are kept. A NaN in the state is cleared here, and nowhere else.
	constexpr void Reset() {
		state = ColumnVector<N, Type>{};
	}


	// One step with a scalar input, for a block with one input and one output: the output of the state before the step.
	constexpr Type Update(Type input) requires (M == 1 && P == 1) {
		ColumnVector<M, Type> command{};
		command(0, 0) = input;
		return Advance(command)(0, 0);
	}


	// One step with the input as a column, for any sizes: the output of the state before the step.
	constexpr ColumnVector<P, Type> Update(const ColumnVector<M, Type>& input) {
		return Advance(input);
	}


	// The input u = -K xhat of a block with feedback and no reference.
	constexpr ColumnVector<M, Type> Control(const ColumnVector<N, Type>& estimate) const requires (hasFeedback && !hasReference) {
		return (feedbackGain * estimate) * Type(-1);
	}


	// The input u = Nbar r of a block with a reference and no feedback.
	constexpr ColumnVector<M, Type> Control(const ColumnVector<P, Type>& target) const requires (hasReference && !hasFeedback) {
		return referenceGain * target;
	}


	// The input u = Nbar r - K xhat of a block with both modules.
	constexpr ColumnVector<M, Type> Control(const ColumnVector<P, Type>& target, const ColumnVector<N, Type>& estimate) const
		requires (hasReference && hasFeedback) {
		return (referenceGain * target) - (feedbackGain * estimate);
	}


	// Replaces K. A NaN or an infinity is refused with invalidParameter, and the gains stay.
	constexpr ResultStatus SetGains(const Matrix<M, N, Type>& value) requires (hasFeedback) {
		if (!AllFinite(value)) {
			return ResultStatus::invalidParameter;
		}

		feedbackGain = value;
		return ResultStatus::ok;
	}


	// Replaces Nbar. A NaN or an infinity is refused with invalidParameter, and the gain stays.
	constexpr ResultStatus SetReferenceGain(const Matrix<M, P, Type>& value) requires (hasReference) {
		if (!AllFinite(value)) {
			return ResultStatus::invalidParameter;
		}

		referenceGain = value;
		return ResultStatus::ok;
	}


private:
	constexpr ColumnVector<P, Type> Advance(const ColumnVector<M, Type>& input) {
		ColumnVector<P, Type> output = (systemC * state) + (systemD * input);
		state = (systemA * state) + (systemB * input);
		return output;
	}
};


}
