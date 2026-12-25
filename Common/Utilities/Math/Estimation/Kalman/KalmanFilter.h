#pragma once
#include <Utilities/CompileTime/BuilderFunction.h>
#include <Utilities/CompileTime/OptionalStage.h>
#include <Utilities/Math/Estimation/Kalman/KalmanBuilder.h>
#include <Utilities/Math/Matrix/Cholesky.h>
#include <Utilities/Math/Matrix/Matrix.h>
#include <Utilities/Math/Setters.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>


// A linear Kalman filter of a fixed-size state, with the time update and the measurement update. Equations of Welch and Bishop,
// "An Introduction to the Kalman Filter", UNC TR 95-041 (updated 2004): the time update x- = F x + B u and P- = F P F' + Q (eqs 1.9
// and 1.10); the gain K = P- H' (H P- H' + R)^-1 (eq 1.11); the update x = x- + K (z - H x-) (eq 1.12) and P = (I - K H) P- (eq 1.13).
// The Joseph form of the covariance, P = (I - K H) P- (I - K H)' + K R K', is the option JosephForm; it is eq. (5c) of arXiv:1702.08061
// (as restated there, citing Bucy and Joseph 1968, Filtering for Stochastic Processes, which was not read). The inverse of the innovation covariance S = H P- H' + R is a division for one measurement, and a Cholesky
// factorization (Matrix/Cholesky.h) for more.
//
// The filter is defined by its builder: Estimation::Kalman<+[] { return KalmanBuilder<float>().Transition(F).Process(Q)
// .Measurement(H, R); }>. The model matrices are constants of the type, so only the state, the covariance, the gain and the two noise
// matrices are stored, the noise matrices so that they can be set at run time. A steady filter stores its state and its gain only: its
// gain is a constant of the type, so it has no covariance and no noise.
//
// Per tick, without a control input, the cost is the two matrix products of the time update, and the measurement update. For a single
// measurement the gain is one reciprocal, and the state and covariance updates are products of N by N matrices. There is no exp and no
// libm call on this path.
//
// Run-time values: SetProcessNoise and SetMeasurementNoise take values that are checked and refused as ResultStatus, and a refused value
// keeps the old one. Reset sets the state and the covariance. Update returns singular, and keeps the state and the covariance, when
// the innovation covariance is not positive definite.
namespace Estimation {


namespace KalmanDetail {


// A noise matrix is refused with outOfRange when an element is not finite, and with invalidParameter when it is not symmetric, or when a
// diagonal element is below the minimum (zero for the process noise, above zero for the measurement noise).
template<std::size_t Size, MatrixScalar T>
ResultStatus CheckNoise(const Matrix<Size, Size, T>& noise, bool allowZero) {
	for (std::size_t row = 0; row < Size; row++) {
		for (std::size_t column = 0; column < Size; column++) {
			if (!Setters::ValueFits<T>(noise(row, column))) {
				return ResultStatus::outOfRange;
			}
		}
	}

	for (std::size_t row = 0; row < Size; row++) {
		const bool diagonalOk = allowZero ? noise(row, row) >= T{0} : noise(row, row) > T{0};
		if (!diagonalOk) {
			return ResultStatus::invalidParameter;
		}

		for (std::size_t column = row + 1; column < Size; column++) {
			if (noise(row, column) != noise(column, row)) {
				return ResultStatus::invalidParameter;
			}
		}
	}

	return ResultStatus::ok;
}


// The covariance and the noise matrices of a running filter. A steady filter has none of them: its gain is a constant of its type and its
// noise cannot be set, so the stage is empty and takes no storage.
template<MatrixScalar T, std::size_t N, std::size_t M>
struct KalmanRunning {
	Matrix<N, N, T> covariance;
	Matrix<N, N, T> processNoise;
	Matrix<M, M, T> measurementNoise;


	constexpr KalmanRunning(const Matrix<N, N, T>& process, const Matrix<M, M, T>& measurement) :
		covariance{},
		processNoise{ process },
		measurementNoise{ measurement } {
	}
};


}


// A Kalman filter whose configuration is the builder returned by Make. Predict and Update are the two steps of one tick.
template<auto Make>
requires BuilderFunction<Make>
class Kalman {
	using Config = decltype(Make());
	using Type = typename Config::Type;

	static constexpr std::size_t stateSize = Config::stateSize;
	static constexpr std::size_t measurementSize = Config::measurementSize;
	static constexpr std::size_t controlSize = Config::controlSize;
	static constexpr Config config = Make();

	ColumnVector<stateSize, Type> state;
	Matrix<stateSize, measurementSize, Type> gain;
	[[no_unique_address]] OptionalStage<!Config::steady, KalmanDetail::KalmanRunning<Type, stateSize, measurementSize>> running{
		config.process, config.measurementNoise };


public:


	// The time update without a control input: x- = F x, P- = F P F' + Q.
	void Predict() requires (controlSize == 0) {
		state = config.transition * state;
		if constexpr (!Config::steady) {
			running.covariance = config.transition * running.covariance * config.transition.Transposed() + running.processNoise;
		}
	}


	// The time update with a control input: x- = F x + B u, P- = F P F' + Q.
	void Predict(const ColumnVector<controlSize, Type>& input) requires (controlSize > 0) {
		state = config.transition * state + config.control.matrix * input;
		if constexpr (!Config::steady) {
			running.covariance = config.transition * running.covariance * config.transition.Transposed() + running.processNoise;
		}
	}


	// The measurement update with the measurement z of measurementSize elements. Returns singular, and keeps the state and the covariance,
	// when the innovation covariance S = H P- H' + R is not positive definite.
	//
	// The same update is written out in ExtendedKalman.h and not shared with it. The measurement matrix H is a constant of the type here,
	// so its products fold into immediates; a shared form would read H through the model, and that costs M4 text on rows 5 to 7 of the
	// size table.
	ResultStatus Update(const ColumnVector<measurementSize, Type>& measurement) {
		if constexpr (Config::steady) {
			const ColumnVector<measurementSize, Type> residual = measurement - config.measurement * state;
			state = state + config.steadyGain.gain * residual;
			return ResultStatus::ok;
		} else {
			const Matrix<stateSize, measurementSize, Type> crossCovariance = running.covariance * config.measurement.Transposed();
			const Matrix<measurementSize, measurementSize, Type> innovationCovariance =
				config.measurement * crossCovariance + running.measurementNoise;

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

			const ColumnVector<measurementSize, Type> residual = measurement - config.measurement * state;
			state = state + nextGain * residual;
			if constexpr (Config::josephForm) {
				const Matrix<stateSize, stateSize, Type> complement =
					Matrix<stateSize, stateSize, Type>::Identity() - nextGain * config.measurement;
				running.covariance = complement * running.covariance * complement.Transposed()
					+ nextGain * running.measurementNoise * nextGain.Transposed();
			} else {
				running.covariance = running.covariance - (nextGain * config.measurement) * running.covariance;
			}

			gain = nextGain;
			return ResultStatus::ok;
		}
	}


	// The measurement update with one measurement, for a filter whose measurement has one element.
	ResultStatus Update(Type value) requires (measurementSize == 1) {
		return Update(ColumnVector<1, Type>{{ value }});
	}


	// Sets the state and the covariance, and clears the gain. The filter starts from zero when Reset() has no arguments.
	void Reset(const ColumnVector<stateSize, Type>& initialState, const Matrix<stateSize, stateSize, Type>& initialCovariance) {
		state = initialState;
		if constexpr (!Config::steady) {
			running.covariance = initialCovariance;
		}

		gain = Matrix<stateSize, measurementSize, Type>{};
	}


	void Reset() {
		Reset(ColumnVector<stateSize, Type>{}, Matrix<stateSize, stateSize, Type>{});
	}


	// The state estimate x, of stateSize elements, after the last update (or the last prediction).
	const ColumnVector<stateSize, Type>& State() const {
		return state;
	}


	// The covariance P, the one of the last update (or of the last prediction, before an update).
	const Matrix<stateSize, stateSize, Type>& Covariance() const requires (!Config::steady) {
		return running.covariance;
	}


	// The gain K of the last update. A steady filter has the constant gain of its recurrence.
	const Matrix<stateSize, measurementSize, Type>& Gain() const {
		if constexpr (Config::steady) {
			return config.steadyGain.gain;
		} else {
			return gain;
		}
	}


	// The steady gain of the filter type, for a filter built with SteadyState.
	static constexpr Matrix<stateSize, measurementSize, Type> SteadyGainValue() requires (Config::steady) {
		return config.steadyGain.gain;
	}


	const Matrix<stateSize, stateSize, Type>& ProcessNoise() const requires (!Config::steady) {
		return running.processNoise;
	}


	const Matrix<measurementSize, measurementSize, Type>& MeasurementNoise() const requires (!Config::steady) {
		return running.measurementNoise;
	}


	// Sets the process noise Q. It must be symmetric with a diagonal of zero or more; a NaN is outOfRange. A refused value keeps the old one.
	// A steady filter has its gain fixed by the builder, so its noise is not set at run time.
	ResultStatus SetProcessNoise(const Matrix<stateSize, stateSize, Type>& noise) requires (!Config::steady) {
		const ResultStatus status = KalmanDetail::CheckNoise<stateSize, Type>(noise, true);
		if (status != ResultStatus::ok) {
			return status;
		}

		running.processNoise = noise;
		return ResultStatus::ok;
	}


	// Sets the measurement noise R, a matrix of measurementSize by measurementSize, which must be symmetric with a positive diagonal.
	ResultStatus SetMeasurementNoise(const Matrix<measurementSize, measurementSize, Type>& noise) requires (!Config::steady) {
		const ResultStatus status = KalmanDetail::CheckNoise<measurementSize, Type>(noise, false);
		if (status != ResultStatus::ok) {
			return status;
		}

		running.measurementNoise = noise;
		return ResultStatus::ok;
	}


	// Sets the measurement noise of a one-element measurement: a number that is above zero. A NaN is outOfRange.
	ResultStatus SetMeasurementNoise(Type value) requires (measurementSize == 1 && !Config::steady) {
		return SetMeasurementNoise(Matrix<1, 1, Type>{{ value }});
	}


};


}
