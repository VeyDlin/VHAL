#pragma once
#include <Utilities/CompileTime/Require.h>
#include <Utilities/Math/Control/ControlCommon.h>
#include <Utilities/Math/Matrix/Matrix.h>
#include <cstddef>
#include <cstdint>
#include <type_traits>


// The configuration of a discrete state-space block: x[k+1] = A x[k] + B u[k], y[k] = C x[k] + D u[k], with the optional state feedback
// u = Nbar r - K xhat and the reference gain Nbar. The sizes are not written twice: System(A, B, C, D) takes them from the matrices,
// so the state count N, the input count M and the output count P are template arguments of the builder that System returns.
//
// The step, the output and the feedback law are the definitions of this block: the output of the state before a step, then the
// state update, and u = Nbar r - K xhat with Nbar given. The block does not design K or Nbar; they are the caller's values.
//
// A module is a type in the builder's list. A module that is not chosen has no member and no field, which the block checks with the
// tags. Every message starts with "StateSpace: ".
namespace Control {


namespace StateSpaceTag {


struct Feedback {
};


struct Reference {
};


struct FixedRate {
};


}


// True when every element of a matrix is finite (IsFinite of ControlCommon.h, element by element). The builder and the run-time setters
// share this test.
template<std::size_t R, std::size_t C, MatrixScalar T>
constexpr bool AllFinite(const Matrix<R, C, T>& value) {
	for (std::size_t index = 0; index < R * C; index++) {
		if (!IsFinite(value.elements[index])) {
			return false;
		}
	}

	return true;
}


// The matrices and the constants of a builder. Feedback and Reference are zero unless their modules are chosen.
template<MatrixScalar T, std::size_t N, std::size_t M, std::size_t P>
struct StateSpaceSettings {
	Matrix<N, N, T> a{};
	Matrix<N, M, T> b{};
	Matrix<P, N, T> c{};
	Matrix<P, M, T> d{};
	Matrix<M, N, T> feedback{};
	Matrix<M, P, T> reference{};
	std::uint32_t frequency = 0;
};


template<MatrixScalar T, std::size_t N, std::size_t M, std::size_t P, typename... Tags>
class StateSpaceSystem;


// The builder before System: it has no sizes, so only System is a member. Any other call is a compile error.
template<MatrixScalar T>
class StateSpaceBuilder {
public:
	static constexpr bool isSystem = false;


	template<std::size_t N, std::size_t M, std::size_t P>
	constexpr StateSpaceSystem<T, N, M, P> System(const Matrix<N, N, T>& a, const Matrix<N, M, T>& b, const Matrix<P, N, T>& c,
		const Matrix<P, M, T>& d) const {
		Require<"StateSpace: System matrices must be finite">(AllFinite(a) && AllFinite(b) && AllFinite(c) && AllFinite(d));
		StateSpaceSystem<T, N, M, P> result;
		result.settings.a = a;
		result.settings.b = b;
		result.settings.c = c;
		result.settings.d = d;
		return result;
	}
};


// The builder after System. Its type is the sizes and the list of the modules chosen so far.
template<MatrixScalar T, std::size_t N, std::size_t M, std::size_t P, typename... Tags>
class StateSpaceSystem {
public:
	static constexpr bool isSystem = true;
	static constexpr std::size_t states = N;
	static constexpr std::size_t inputs = M;
	static constexpr std::size_t outputs = P;
	using ValueType = T;
	using FeedbackNext = StateSpaceSystem<T, N, M, P, Tags..., StateSpaceTag::Feedback>;
	using ReferenceNext = StateSpaceSystem<T, N, M, P, Tags..., StateSpaceTag::Reference>;
	using RateNext = StateSpaceSystem<T, N, M, P, Tags..., StateSpaceTag::FixedRate>;


	template<typename Module>
	static constexpr bool Has = (std::is_same_v<Module, Tags> || ...);


	StateSpaceSettings<T, N, M, P> settings;


	// The state feedback u = -K xhat (with a reference, u = Nbar r - K xhat). K is M by N, so a K of another size is refused.
	template<std::size_t R, std::size_t C>
	constexpr FeedbackNext StateFeedback(const Matrix<R, C, T>& k) const {
		Require<"StateSpace: StateFeedback needs K of M by N">(R == M && C == N);
		Require<"StateSpace: StateFeedback is given once">(!Has<StateSpaceTag::Feedback>);
		FeedbackNext result;
		result.settings = settings;
		if constexpr (R == M && C == N) {
			result.settings.feedback = k;
		}

		return result;
	}


	// The reference gain Nbar, M by P: the input u = Nbar r when no feedback is chosen, and u = Nbar r - K xhat with the feedback.
	template<std::size_t R, std::size_t C>
	constexpr ReferenceNext Reference(const Matrix<R, C, T>& nbar) const {
		Require<"StateSpace: Reference needs Nbar of M by P">(R == M && C == P);
		Require<"StateSpace: Reference is given once">(!Has<StateSpaceTag::Reference>);
		ReferenceNext result;
		result.settings = settings;
		if constexpr (R == M && C == P) {
			result.settings.reference = nbar;
		}

		return result;
	}


	// The tick rate, in hertz, of the discrete matrices. Required, and given once.
	constexpr RateNext FixedRate(std::uint32_t hertz) const {
		Require<"StateSpace: FixedRate needs a rate above zero">(hertz > 0);
		Require<"StateSpace: FixedRate is given once">(!Has<StateSpaceTag::FixedRate>);
		RateNext result;
		result.settings = settings;
		result.settings.frequency = hertz;
		return result;
	}
};


}
