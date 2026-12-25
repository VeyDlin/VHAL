#pragma once
#include <Utilities/CompileTime/BuilderFunction.h>
#include <Utilities/CompileTime/Require.h>
#include <Utilities/Math/Matrix/Cholesky.h>
#include <Utilities/Math/Matrix/Matrix.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <concepts>
#include <cstddef>


// An extended Kalman filter, Welch and Bishop, "An Introduction to the Kalman Filter", UNC TR 95-041 (updated 2004), section 2. The model
// type holds the nonlinear functions, as static members:
//
//     struct Model {
//         static ColumnVector<N, T> Transition(const ColumnVector<N, T>& x, const ColumnVector<K, T>& u);  // f(x, u), eq 2.1
//         static ColumnVector<M, T> Output(const ColumnVector<N, T>& x);                                  // h(x), eq 2.2
//     };
//
// The Jacobian type holds the matrices of the linearization, also as static members:
//
//     struct Jacobian {
//         static Matrix<N, N, T> Transition(const ColumnVector<N, T>& x, const ColumnVector<K, T>& u);   // F = df/dx, eq 2.5
//         static Matrix<M, N, T> Output(const ColumnVector<N, T>& x);                                     // H = dh/dx, eq 2.6
//     };
//
// The sizes come from the model: N is the state of f's result, K the input of f, and M the output of h. A model without f or h, and a
// Jacobian whose matrices do not have these sizes, are refused at compile time with a message (the checks of Require.h).
//
// The filter is defined by its builder, as the linear one is:
//
//     Estimation::ExtendedKalman<+[] {
//         return Estimation::ExtendedKalmanBuilder<T>()
//             .Model<Model>()
//             .Jacobian<Jacobian>()
//             .Process(Q)
//             .Measurement(R)
//             [.JosephForm()];
//     }>
//
// The noise is additive: the matrices W and V of eqs 2.5 and 2.6 are the identity, so the process noise Q and the measurement noise R
// are the whole noise, and the Jacobians of the noise are not needed. The model and the Jacobian are types with static functions, so
// they hold no data, and the filter holds the state, the covariance and the gain only. The noise matrices are constants of the type; they
// are not set at run time.
//
// One tick, Predict then Update:
//  - Predict(u): x~ = f(x^, u) (eq 2.3); F = df/dx at x^ (eq 2.5); P- = F P F' + Q. The state after Predict is x~.
//  - Update(z): z~ = h(x~) (eq 2.4); H = dh/dx at x~ (eq 2.6); S = H P- H' + R; K = P- H' S^-1 (eq 1.11); x^ = x~ + K (z - z~) (eq 2.13);
//    P = (I - K H) P- (eq 1.13), or the Joseph form P = (I - K H) P- (I - K H)' + K R K' with JosephForm().
//
// For a model that is linear, f(x, u) = F x + B u and h(x) = H x with the constant Jacobians F and H, the filter computes the same
// operations as the linear Kalman filter of KalmanFilter.h, so the two are equal bit for bit (see the test).
//
// Per tick, the cost is the two Jacobian evaluations of the model, the products of N by N matrices, and the gain. For a single output
// the gain is one reciprocal, and there is no exp and no libm call on the path of the filter itself; the functions of the model are the
// caller's.
//
// Update returns singular, and keeps the state and the covariance, when the innovation covariance is not positive definite.
namespace Estimation {


namespace ExtendedKalmanDetail {


// The signature of a model's transition: f(x, u) with the state x of N elements and the input u of K elements, returning N elements.
template<typename Fn>
struct TransitionSignature {
	static constexpr bool valid = false;
};


template<MatrixScalar T, std::size_t N, std::size_t K>
struct TransitionSignature<ColumnVector<N, T>(*)(const ColumnVector<N, T>&, const ColumnVector<K, T>&)> {
	static constexpr bool valid = true;
	static constexpr std::size_t stateSize = N;
	static constexpr std::size_t inputSize = K;
};


// The signature of a model's output: h(x) with the state x of N elements, returning M elements.
template<typename Fn>
struct OutputSignature {
	static constexpr bool valid = false;
};


template<MatrixScalar T, std::size_t N, std::size_t M>
struct OutputSignature<ColumnVector<M, T>(*)(const ColumnVector<N, T>&)> {
	static constexpr bool valid = true;
	static constexpr std::size_t stateSize = N;
	static constexpr std::size_t measurementSize = M;
};


// The sizes of a model: the state N, the input K and the measurement M. Instantiated only for a model that has f and h.
template<typename Mdl>
struct ModelSizes {
	static constexpr std::size_t stateSize = TransitionSignature<decltype(&Mdl::Transition)>::stateSize;
	static constexpr std::size_t inputSize = TransitionSignature<decltype(&Mdl::Transition)>::inputSize;
	static constexpr std::size_t measurementSize = OutputSignature<decltype(&Mdl::Output)>::measurementSize;
};


template<typename Mdl>
concept HasTransition = requires {
	&Mdl::Transition;
};


template<typename Mdl>
concept HasOutput = requires {
	&Mdl::Output;
};


// The Jacobian's matrices, by their signatures: F of N by N for f, and H of M by N for h.
template<typename Jac, typename T, std::size_t N, std::size_t K>
concept JacobianTransitionShape = requires(const ColumnVector<N, T>& x, const ColumnVector<K, T>& u) {
	{ Jac::Transition(x, u) } -> std::same_as<Matrix<N, N, T>>;
};


template<typename Jac, typename T, std::size_t N, std::size_t M>
concept JacobianOutputShape = requires(const ColumnVector<N, T>& x) {
	{ Jac::Output(x) } -> std::same_as<Matrix<M, N, T>>;
};


}


using ExtendedKalmanDetail::ModelSizes;


// The finished configuration: the model and the Jacobian types, the noise matrices, and the sizes N (state), M (measurement), K (input).
// The Joseph flag selects the covariance update.
template<MatrixScalar T, typename Mdl, typename Jac, std::size_t N, std::size_t M, std::size_t K, bool Joseph>
struct ExtendedKalmanModel {
	using Type = T;
	using Model = Mdl;
	using Jacobian = Jac;

	static constexpr std::size_t stateSize = N;
	static constexpr std::size_t measurementSize = M;
	static constexpr std::size_t inputSize = K;
	static constexpr bool josephForm = Joseph;

	Matrix<N, N, T> process;
	Matrix<M, M, T> measurementNoise;


	// The measurement update takes the Joseph form of the covariance, which stays symmetric and positive semidefinite in finite precision.
	constexpr ExtendedKalmanModel<T, Mdl, Jac, N, M, K, true> JosephForm() const requires (!Joseph) {
		return ExtendedKalmanModel<T, Mdl, Jac, N, M, K, true>{ process, measurementNoise };
	}
};


// The builder's plant after Process: the process noise Q, which the Measurement step completes.
template<MatrixScalar T, typename Mdl, typename Jac>
struct ExtendedKalmanPlant {
	static constexpr std::size_t stateSize = ModelSizes<Mdl>::stateSize;
	static constexpr std::size_t measurementSize = ModelSizes<Mdl>::measurementSize;
	static constexpr std::size_t inputSize = ModelSizes<Mdl>::inputSize;

	Matrix<stateSize, stateSize, T> process;


	// The measurement noise R of M by M. A one-output measurement takes R as a number, which must be above zero.
	constexpr ExtendedKalmanModel<T, Mdl, Jac, stateSize, measurementSize, inputSize, false> Measurement(
		const Matrix<measurementSize, measurementSize, T>& noise) const {
		return ExtendedKalmanModel<T, Mdl, Jac, stateSize, measurementSize, inputSize, false>{ process, noise };
	}


	constexpr ExtendedKalmanModel<T, Mdl, Jac, stateSize, measurementSize, inputSize, false> Measurement(T noise) const
		requires (measurementSize == 1) {
		return Measurement(Matrix<1, 1, T>{{ noise }});
	}
};


// The builder's step after Jacobian: the sizes are known from the model and the Jacobian, and Process takes the noise of N by N.
template<MatrixScalar T, typename Mdl, typename Jac>
struct ExtendedKalmanJacobianStep {
	static constexpr std::size_t stateSize = ModelSizes<Mdl>::stateSize;


	constexpr ExtendedKalmanPlant<T, Mdl, Jac> Process(const Matrix<stateSize, stateSize, T>& noise) const {
		return ExtendedKalmanPlant<T, Mdl, Jac>{ noise };
	}
};


// The builder's step after Model: Jacobian takes the Jacobian type, whose matrices are checked against the model's sizes.
template<MatrixScalar T, typename Mdl>
struct ExtendedKalmanModelStep {
	template<typename Jac>
	constexpr ExtendedKalmanJacobianStep<T, Mdl, Jac> Jacobian() const {
		Require<"ExtendedKalman: the Jacobian has no static Transition(x, u) function">(ExtendedKalmanDetail::HasTransition<Jac>);
		Require<"ExtendedKalman: the Jacobian has no static Output(x) function">(ExtendedKalmanDetail::HasOutput<Jac>);
		Require<"ExtendedKalman: the Jacobian's Transition is not the N by N matrix of the model">(
			ExtendedKalmanDetail::JacobianTransitionShape<Jac, T, ModelSizes<Mdl>::stateSize, ModelSizes<Mdl>::inputSize>);
		Require<"ExtendedKalman: the Jacobian's Output is not the M by N matrix of the model">(
			ExtendedKalmanDetail::JacobianOutputShape<Jac, T, ModelSizes<Mdl>::stateSize, ModelSizes<Mdl>::measurementSize>);
		return ExtendedKalmanJacobianStep<T, Mdl, Jac>{};
	}
};


// The first builder: the number type. Model takes the model type, which must have a static Transition and a static Output.
template<MatrixScalar T>
struct ExtendedKalmanBuilder {
	using Type = T;


	// A model without a static Transition(x, u) or Output(x) is refused by the constraint: the diagnostic names the concept that fails.
	template<typename Mdl>
	requires (ExtendedKalmanDetail::HasTransition<Mdl> && ExtendedKalmanDetail::HasOutput<Mdl>)
	constexpr ExtendedKalmanModelStep<T, Mdl> Model() const {
		return ExtendedKalmanModelStep<T, Mdl>{};
	}
};


// An extended Kalman filter whose configuration is the builder returned by Make. Predict and Update are the two steps of one tick.
template<auto Make>
requires BuilderFunction<Make>
class ExtendedKalman {
	using Config = decltype(Make());
	using Type = typename Config::Type;
	using Model = typename Config::Model;
	using Jacobian = typename Config::Jacobian;

	static constexpr std::size_t stateSize = Config::stateSize;
	static constexpr std::size_t measurementSize = Config::measurementSize;
	static constexpr std::size_t inputSize = Config::inputSize;
	static constexpr Config config = Make();

	ColumnVector<stateSize, Type> state;
	Matrix<stateSize, stateSize, Type> covariance;
	Matrix<stateSize, measurementSize, Type> gain;


public:


	// The time update with the input u: x~ = f(x^, u), P- = F P F' + Q, with F at the state before the update.
	void Predict(const ColumnVector<inputSize, Type>& input) {
		const Matrix<stateSize, stateSize, Type> transitionJacobian = Jacobian::Transition(state, input);
		state = Model::Transition(state, input);
		covariance = transitionJacobian * covariance * transitionJacobian.Transposed() + config.process;
	}


	// The time update with one input, for a model whose input has one element.
	void Predict(Type input) requires (inputSize == 1) {
		Predict(ColumnVector<1, Type>{{ input }});
	}


	// The measurement update with the measurement z of measurementSize elements. Returns singular, and keeps the state and the covariance,
	// when the innovation covariance S = H P- H' + R is not positive definite.
	ResultStatus Update(const ColumnVector<measurementSize, Type>& measurement) {
		const ColumnVector<measurementSize, Type> predicted = Model::Output(state);
		const Matrix<measurementSize, stateSize, Type> observation = Jacobian::Output(state);

		const Matrix<stateSize, measurementSize, Type> crossCovariance = covariance * observation.Transposed();
		const Matrix<measurementSize, measurementSize, Type> innovationCovariance = observation * crossCovariance + config.measurementNoise;

		Matrix<stateSize, measurementSize, Type> nextGain;
		if constexpr (measurementSize == 1) {
			const Type variance = innovationCovariance(0, 0);
			if (!(variance > Type{0})) {
				return ResultStatus::singular;
			}

			nextGain = crossCovariance * (Type{1} / variance);
		} else {
			Result<CholeskyDecomposition<measurementSize, Type>, ResultStatus> factor =
				CholeskyDecomposition<measurementSize, Type>::Factor(innovationCovariance);
			if (factor.IsErr()) {
				return ResultStatus::singular;
			}

			nextGain = crossCovariance * factor.Value().Inverse();
		}

		const ColumnVector<measurementSize, Type> residual = measurement - predicted;
		state = state + nextGain * residual;
		if constexpr (Config::josephForm) {
			const Matrix<stateSize, stateSize, Type> complement = Matrix<stateSize, stateSize, Type>::Identity() - nextGain * observation;
			covariance = complement * covariance * complement.Transposed() + nextGain * config.measurementNoise * nextGain.Transposed();
		} else {
			covariance = covariance - (nextGain * observation) * covariance;
		}

		gain = nextGain;
		return ResultStatus::ok;
	}


	// The measurement update with one output, for a model whose measurement has one element.
	ResultStatus Update(Type value) requires (measurementSize == 1) {
		return Update(ColumnVector<1, Type>{{ value }});
	}


	// Sets the state and the covariance, and clears the gain.
	void Reset(const ColumnVector<stateSize, Type>& initialState, const Matrix<stateSize, stateSize, Type>& initialCovariance) {
		state = initialState;
		covariance = initialCovariance;
		gain = Matrix<stateSize, measurementSize, Type>{};
	}


	void Reset() {
		Reset(ColumnVector<stateSize, Type>{}, Matrix<stateSize, stateSize, Type>{});
	}


	// The state estimate x^, after the last update, or x~ after a prediction without an update.
	const ColumnVector<stateSize, Type>& State() const {
		return state;
	}


	// The covariance P, after the last update, or P- after a prediction without an update.
	const Matrix<stateSize, stateSize, Type>& Covariance() const {
		return covariance;
	}


	// The gain K of the last update.
	const Matrix<stateSize, measurementSize, Type>& Gain() const {
		return gain;
	}
};


}
