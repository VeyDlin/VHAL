#pragma once
#include <Utilities/CompileTime/Require.h>
#include <Utilities/Math/ConstexprMath.h>
#include <Utilities/Math/FOC/LoopBuilder.h>
#include <Utilities/Math/FOC/LoopState.h>
#include <Utilities/Math/FOC/ParkRotation.h>
#include <Utilities/Math/FOC/SlidingModeObserver.h>
#include <Utilities/Math/FOC/SpeedMeasure.h>
#include <Utilities/Math/FOC/TurnTrig.h>
#include <Utilities/Math/FOC/Modules/Angle/AbsoluteSensor.h>
#include <Utilities/Math/FOC/Modules/Option/LibraryTrig.h>
#include <Utilities/Math/FOC/Modules/Sensing/CurrentSense.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/IQMath/IQMath.h>
#include <Utilities/Math/IQMath/IQSqrt.h>
#include <Utilities/Math/NumberRange.h>
#include <Utilities/Math/PID/Controller.h>
#include <Utilities/Math/SquareRoot.h>
#include <Utilities/Math/Trig.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cmath>
#include <concepts>
#include <cstdint>
#include <numbers>
#include <type_traits>


// Sensorless electrical angle of a PMSM from the sliding mode current observer (SlidingModeObserver.h). The angle source of the loop
// that needs CurrentSense; the torque path is any of the loop's (VoltageMode or CurrentLoop).
//
// Observer. Per tick (SlidingModeObserver::Resolve), with the stationary voltage v of the last period and the stationary current i:
//   est(k) = F est(k-1) + G (v(k) - e(k-1) - z(k-1)),   err(k) = est(k) - i(k),   z(k) = D err(k),   e(k) = (1 - K) e(k-1) + K z(k),
// with F = exp(-Rs Ts / Ls), G = Vb / (Ib Rs) (1 - F), D = 2 Kslide (z is 2 Kslide times the error, saturated at E0) and K = Kslf. The
// observer's angle is the angle of e, atan2(-e_alpha, e_beta). F and G are computed at build (ConstexprMath), so the loop is
// constant-initialized.
//
// Plant. The stator current of the PMSM over one tick, with the back EMF E(t) rotating at the electrical speed W (rad/s) and the
// voltage v held in the stator frame, is the exact zero-order-hold equivalent
//   i(k) = F i(k-1) + G (v(k) - c E(k-1)),   c = Rs (Q - F) / ((Rs + j W Ls) (1 - F)),   Q = exp(j 2 pi w),   w = W Ts / (2 pi)
// (the integral of the rotating phasor e^{j W s} with the current's decay over the tick: c tends to 1 as W tends to 0). Complex
// phasors: each stationary pair (alpha, beta) is X = beta - j alpha; then the EMF (-E sin theta, E cos theta) is E e^{j theta}, and the
// observer's angle is the phase of its e.
//
// Transfer. In the boundary layer (|err| < E0, so z is linear in the error) the steady state of the two equations at a phasor
// amplitude E is
//   T(Q) = e / E = c K Q D G / ((Q - F)(Q - 1 + K) + G D ((1 + K) Q - (1 - K))).
// Its limit for large D is K c Q / ((1 + K) Q - (1 - K)); at w = 0 it is the real gain c D G / ((1 - F) + 2 G D), which tends to 1/2.
// The phase of T is the lag of the observer's angle (the uncompensated angle lags the electrical angle by -arg T). The check against
// the code is in TestLoopSensorless.cpp (TransferChecks): the estimator fed the discrete plant with a rotating back EMF agrees with T
// to 1e-14 in double.
//
// Boundary layer. The steady error amplitude is |err| = |c| |E| G |Q - 1 + K| / |den|, with den the denominator of T. The linear model
// holds while |err| < E0 on every sample, which is the sufficient condition |E| < E0 |den| / (|c| G |Q - 1 + K|), in per unit of Vb.
// Above it the sliding term saturates and the transfer does not apply: that configuration is outside the model.
//
// The transfer table. T depends on the speed and on the gains, and the gains are build-time values, so T is a table of the lag
// -arg T / (2 pi) (turns) and of |T| over the speed magnitude |w| from 0 to the top speed, computed at build in double and rounded once
// to the number type. The table has N = transferTableSteps intervals of width h = top / N (turns per tick). The period's retune is an
// index floor(|w| N / top) and a linear interpolation between two entries, in the number type; for |w| at or above the top the last
// entry holds. The lag is odd in w (T(-w) is the conjugate of T(w), so arg T is odd), and |T| is even. The table is a constant of the
// loop (flash): (N + 1) entries of the lag and of the magnitude, 2 (N + 1) words of the number type, 520 bytes for float and IQ24.
//
// Interpolation bound. The error of linear interpolation between two entries a cell apart is at most h^2 / 8 times the largest |phase''|
// on the cell. Its estimate here is max|phase''| about 2 max|D_i| / h^2, where D_i is the second difference of the exact table
// (D_i = h^2 phase''(xi) for some xi in the cell pair, so |D_i| / h^2 is the size of phase'' on the cell, and the factor 2 is the margin
// for the h^4 term). So the bound is B = max|D_i| / 4, for the lag and for the magnitude. The build checks it: at the midpoint of every
// cell the interpolated value differs from the exact value by at most B (a constant expression that fails to compile otherwise).
//
// Compensation. The module adds the interpolated lag (turns) to the observer's angle and wraps the sum with Fraction. The table is
// read once per speed period, from the speed of the period that has ended. The cost of the retune is a comparison, a division, a
// multiplication, one index and two interpolations of the number type; no library call.
//
// IsConverged. The back EMF magnitude |e| (per unit of Vb) against the expected |e| = convergedFraction |T| psi W / Vb, held for
// speedRatio ticks: |T| is the interpolated magnitude of the table.
//
// The compensated angle is the loop's angle; the uncompensated one is a readout. The gains are build-time values (SmoConfig): the
// module has no run-time setter for them, since the table depends on them.
namespace FOC {


// The number of intervals of the transfer table over the speed magnitude. The table has one more entry (the top speed).
constexpr uint32 transferTableSteps = 64;


// The build-time values of the sensorless angle, in SI units except where said. Each value is checked by the builder.
struct SmoConfig {
	double sampleRate = 0;          // Hz, the rate of the ticks (Ts = 1 / sampleRate), at least 1
	double voltageBase = 0;         // Vb, volts that 1.0 per unit of vd and vq means (the nominal bus)
	double currentBase = 0;         // Ib, amperes that 1.0 per unit of the sensed current means
	double resistance = 0;          // Rs, ohm, positive
	double inductance = 0;          // Ls, henry, positive
	double slidingGain = 0;         // Kslide, per unit, positive
	double filterGain = 0;          // Kslf, in (0, 1]: the bandwidth of the back EMF filter
	double errorLimit = 0;          // E0, per unit, positive: the saturation of the current error
	double fluxLinkage = 0;         // psi, volt seconds (Wb), positive: used by IsConverged
	double convergedFraction = 0;   // in (0, 1]: the fraction of the expected back EMF that IsConverged needs
	uint32 speedRatio = 0;          // ticks in a speed period, at least 1
	double topElectricalSpeed = 0;  // electrical turns per second: the transfer table covers the speed magnitude up to it
};


// A complex value, for the transfer (computed in double at build, and in the number type nowhere).
template<std::floating_point R>
struct SmoComplex {
	R re = R(0);
	R im = R(0);


	static constexpr SmoComplex Sum(SmoComplex a, SmoComplex b) {
		return SmoComplex{a.re + b.re, a.im + b.im};
	}


	static constexpr SmoComplex Product(SmoComplex a, SmoComplex b) {
		return SmoComplex{a.re * b.re - a.im * b.im, a.re * b.im + a.im * b.re};
	}


	static constexpr SmoComplex Quotient(SmoComplex a, SmoComplex b) {
		const R denominator = b.re * b.re + b.im * b.im;
		return SmoComplex{(a.re * b.re + a.im * b.im) / denominator, (a.im * b.re - a.re * b.im) / denominator};
	}
};


// The transfer table of one loop: the top speed in turns per tick, and the lag and the magnitude of T at the speeds i top / N.
template<RealType T>
struct SmoTransferTable {
	T topTurnsPerTick = T(0);
	std::array<T, transferTableSteps + 1> lag{};
	std::array<T, transferTableSteps + 1> magnitude{};
};


// The exact table in double, with the bounds of the interpolation and the result of the midpoint check. It is built in constant
// expressions only: the builder evaluates it, and its midpoint result is a Require of the builder.
struct SmoExactTable {
	std::array<double, transferTableSteps + 1> lag{};
	std::array<double, transferTableSteps + 1> magnitude{};
	double topTurnsPerTick = 0;
	double lagBound = 0;
	double magnitudeBound = 0;
	bool midpointsWithin = false;


	static constexpr double Absolute(double value) {
		return value < 0.0 ? -value : value;
	}


	// The transfer T at w turns per tick (w at least 0), in double: the closed form of the header, with F and G from the configuration.
	static constexpr SmoComplex<double> TransferAt(const SmoConfig& config, double turnsPerTick) {
		const double oneMinusF = -ConstexprMath::Expm1(-(config.resistance / config.inductance) / config.sampleRate);
		const double f = 1.0 - oneMinusF;
		const double g = config.voltageBase / config.currentBase / config.resistance * oneMinusF;
		const double k = config.filterGain;
		const double d = 2.0 * config.slidingGain;
		const double angle = 2.0 * std::numbers::pi * turnsPerTick;
		const double cosW = ConstexprMath::Cosine(angle);
		const double sinW = ConstexprMath::Sine(angle);
		const double omegaL = angle * config.sampleRate * config.inductance;

		const SmoComplex<double> q{cosW, sinW};
		const SmoComplex<double> qMinusF{cosW - f, sinW};
		const SmoComplex<double> qMinusOnePlusK{cosW - 1.0 + k, sinW};
		const double bCos = g * d * ((1.0 + k) * cosW - (1.0 - k));
		const double bSin = g * d * (1.0 + k) * sinW;
		const SmoComplex<double> denominator = SmoComplex<double>::Sum(SmoComplex<double>::Product(qMinusF, qMinusOnePlusK),
			SmoComplex<double>{bCos, bSin});
		const SmoComplex<double> scaled{qMinusF.re * config.resistance, qMinusF.im * config.resistance};
		const SmoComplex<double> factor = SmoComplex<double>::Quotient(scaled,
			SmoComplex<double>{config.resistance * oneMinusF, omegaL * oneMinusF});
		const double numeratorScale = k * d * g;
		const SmoComplex<double> numerator = SmoComplex<double>::Product(factor,
			SmoComplex<double>{q.re * numeratorScale, q.im * numeratorScale});
		return SmoComplex<double>::Quotient(numerator, denominator);
	}


	static constexpr double LagAt(const SmoConfig& config, double turnsPerTick) {
		const SmoComplex<double> transfer = TransferAt(config, turnsPerTick);
		return -ConstexprMath::Arctangent2(transfer.im, transfer.re) / (2.0 * std::numbers::pi);
	}


	static constexpr double MagnitudeAt(const SmoConfig& config, double turnsPerTick) {
		const SmoComplex<double> transfer = TransferAt(config, turnsPerTick);
		return ConstexprMath::SquareRoot(transfer.re * transfer.re + transfer.im * transfer.im);
	}


	static constexpr SmoExactTable Build(const SmoConfig& config) {
		SmoExactTable table;
		table.topTurnsPerTick = config.topElectricalSpeed / config.sampleRate;
		const double step = table.topTurnsPerTick / static_cast<double>(transferTableSteps);
		for (uint32 i = 0; i <= transferTableSteps; ++i) {
			const double w = step * static_cast<double>(i);
			table.lag[i] = LagAt(config, w);
			table.magnitude[i] = MagnitudeAt(config, w);
		}

		// The bound: a quarter of the largest second difference of the table (the estimate of h^2/8 max|phase''| of the header).
		for (uint32 i = 1; i < transferTableSteps; ++i) {
			const double lagDifference = Absolute(table.lag[i + 1] - 2.0 * table.lag[i] + table.lag[i - 1]) / 4.0;
			const double magnitudeDifference = Absolute(table.magnitude[i + 1] - 2.0 * table.magnitude[i] + table.magnitude[i - 1]) / 4.0;
			if (lagDifference > table.lagBound) {
				table.lagBound = lagDifference;
			}
			if (magnitudeDifference > table.magnitudeBound) {
				table.magnitudeBound = magnitudeDifference;
			}
		}

		// The midpoint check: each cell's midpoint, exact against the average of its ends.
		bool within = true;
		for (uint32 i = 0; i < transferTableSteps; ++i) {
			const double middle = step * (static_cast<double>(i) + 0.5);
			const double lagError = LagAt(config, middle) - 0.5 * (table.lag[i] + table.lag[i + 1]);
			const double magnitudeError = MagnitudeAt(config, middle) - 0.5 * (table.magnitude[i] + table.magnitude[i + 1]);
			within = within && Absolute(lagError) <= table.lagBound && Absolute(magnitudeError) <= table.magnitudeBound;
		}
		table.midpointsWithin = within;
		return table;
	}
};


// The table of the number type: each entry rounded once from the exact table (an IQ takes the nearest raw value of the double).
template<RealType T>
constexpr SmoTransferTable<T> RoundTable(const SmoExactTable& exact) {
	SmoTransferTable<T> table;
	table.topTurnsPerTick = RoundOnce<T>(exact.topTurnsPerTick);
	for (uint32 i = 0; i <= transferTableSteps; ++i) {
		table.lag[i] = RoundOnce<T>(exact.lag[i]);
		table.magnitude[i] = RoundOnce<T>(exact.magnitude[i]);
	}
	return table;
}


// The per-tick computation of the sensorless angle, on its own so that the tests can drive it with given inputs. Its public fields are
// the observer, the speed measure and the estimate's state; the module's Step calls Resolve with the table of the loop.
template<RealType T> requires RangeAtLeast<T, 6.3>
struct SensorlessEstimator {
	SlidingModeObserver<T> observer;                              // the observer: constants, gains and state
	SpeedMeasure<T> measure;                                      // the speed of the observer's angle, in turns per period of speedRatio ticks
	uint32 speedRatio = 1;                                        // ticks in a speed period
	T emfCoefficient = T(0);                                      // convergedFraction psi 2 pi fs / Vb, per unit of Vb per turn per tick
	T lagTurns = T(0);                                            // the lag of the transfer at the speed of the last period (turns)
	T transferMagnitude = T(0);                                   // |T| at the speed of the last period
	uint32 convergedTicks = 0;                                    // consecutive ticks in which the back EMF met its expected value
	T observerAngle = T(0);                                       // the uncompensated angle of the last tick, in turns


	// One tick. vd and vq are the dq voltage of the last period, applied at thetaApplied (the angle of that period); iAlpha and iBeta are
	// the stationary currents of this tick. Returns the compensated angle, in [0, 1).
	template<bool LibraryTrig>
	T Resolve(T vd, T vq, T thetaApplied, T iAlpha, T iBeta, const SmoTransferTable<T>& table) {
		T vAlpha = T(0);
		T vBeta = T(0);
		InversePark<T, LibraryTrig>(vd, vq, thetaApplied, vAlpha, vBeta);

		observer.Set(vAlpha, vBeta, iAlpha, iBeta).Resolve();
		observerAngle = observer.Get().theta;
		if (measure.Measure(observerAngle, speedRatio)) {
			Retune(table);
		}

		typename SlidingModeObserver<T>::BackEmf emf = observer.GetBackEmf();
		T radicand = emf.alpha * emf.alpha + emf.beta * emf.beta;
		T magnitude = T(0);
		if constexpr (IQType<T>) {
			magnitude = sqrt(radicand);
		} else {
			magnitude = SquareRoot(radicand);
		}
		// The expected magnitude at the held speed: convergedFraction psi W / Vb times |T|, with W = 2 pi |w| fs (turns per tick |w|).
		T turnsPerTick = measure.speed / speedRatio;
		T rate = turnsPerTick < T(0) ? -turnsPerTick : turnsPerTick;
		T expected = emfCoefficient * transferMagnitude * rate;
		bool held = expected > T(0) && magnitude >= expected;
		if (!held) {
			convergedTicks = 0;
		} else if (convergedTicks < speedRatio) {
			convergedTicks++;
		}

		return Tag::AbsoluteSensor::Fraction<T>(observerAngle + lagTurns);
	}


	bool IsConverged() const {
		return convergedTicks >= speedRatio;
	}


	// The observer and the speed memory back to their reset values, the same for every stop, start and halt. The transfer of the held
	// speed goes back to zero with the speed.
	void Reset() {
		observer.Reset();
		measure.Reset();
		convergedTicks = 0;
		observerAngle = T(0);
		lagTurns = T(0);
		transferMagnitude = T(0);
	}


	// The lag and |T| at the speed of the period that has just ended, read from the table: the index of |w| / top in the table, and a
	// linear interpolation in the number type. The lag is odd in w, so its sign follows the speed. A speed at or above the top takes the
	// last entry.
	void Retune(const SmoTransferTable<T>& table) {
		const T turnsPerTick = measure.speed / speedRatio;
		const bool negative = turnsPerTick < T(0);
		const T speed = negative ? -turnsPerTick : turnsPerTick;
		T lag = table.lag[transferTableSteps];
		T magnitude = table.magnitude[transferTableSteps];
		if (speed < table.topTurnsPerTick) {
			const T scaled = (speed / table.topTurnsPerTick) * static_cast<T>(transferTableSteps);
			const uint32 index = static_cast<uint32>(scaled);
			const T fraction = scaled - static_cast<T>(index);
			lag = table.lag[index] + fraction * (table.lag[index + 1] - table.lag[index]);
			magnitude = table.magnitude[index] + fraction * (table.magnitude[index + 1] - table.magnitude[index]);
		}
		lagTurns = negative ? -lag : lag;
		transferMagnitude = magnitude;
	}
};


namespace Tag {


struct SensorlessSmo;


}


// The builder method of the sensorless angle.
template<typename Self>
struct SensorlessSmoApi;


// The readouts of the sensorless angle.
template<typename Self, typename T>
struct SensorlessSmoRuntime;


namespace Tag {


struct SensorlessSmo : ModuleTag<Role::angleSource, SensorlessSmo> {
	// The build-time values: the observer's motor values in SetupReal, its gains and error limit, the back EMF coefficient, the speed ratio
	// and the transfer table.
	template<RealType T>
	struct Config {
		typename SlidingModeObserver<T>::MotorParameters motor;
		T slidingGain = T(0);
		T filterGain = T(0);
		T errorLimit = T(0);
		T emfCoefficient = T(0);
		uint32 speedRatio = 1;
		SmoTransferTable<T> table;
	};


	// The run-time values: the per-tick estimator, which holds the observer and the speed memory.
	template<RealType T, typename Chain>
	struct Data {
		SensorlessEstimator<T> estimator;
	};


	template<typename Self>
	using Builder = SensorlessSmoApi<Self>;


	template<typename Self, typename T>
	using Runtime = SensorlessSmoRuntime<Self, T>;


	template<typename Chain>
	static constexpr void Validate(const Chain&) {
		Require<"FOC: SensorlessSmo needs CurrentSense">(Chain::template Has<Tag::CurrentSense>);
	}


	template<typename Chain, typename Bus>
	static constexpr void Init(const Chain& chain, Bus& bus) {
		using T = typename Chain::ValueType;
		const Config<T>& config = chain;
		Data<T, Chain>& data = LoopAccess::template DataOf<SensorlessSmo>(bus);
		data.estimator.observer.constants = SlidingModeObserver<T>::ComputeConstants(config.motor);
		data.estimator.observer.Kslide = config.slidingGain;
		data.estimator.observer.Kslf = config.filterGain;
		data.estimator.observer.E0 = config.errorLimit;
		data.estimator.emfCoefficient = config.emfCoefficient;
		data.estimator.speedRatio = config.speedRatio;
	}


	// The dq voltage of the last period, at the last angle, and the stationary currents of this tick (CurrentSense, which runs first).
	template<typename Chain, typename Bus>
	static constexpr void Step(const Chain& chain, LoopState<typename Chain::ValueType>& state, Bus& bus) {
		using T = typename Chain::ValueType;
		constexpr bool libraryTrig = Chain::template Has<Tag::LibraryTrig>;
		const Config<T>& config = chain;
		Data<T, Chain>& data = LoopAccess::template DataOf<SensorlessSmo>(bus);
		const typename Tag::CurrentSense::template Data<T, Chain>& sense = LoopAccess::template DataOf<Tag::CurrentSense>(bus);
		state.theta = data.estimator.template Resolve<libraryTrig>(state.vd, state.vq, state.theta, sense.alpha, sense.beta, config.table);
	}


	template<typename Bus>
	static constexpr void Reset(Bus& bus) {
		using T = typename Bus::ValueType;
		Data<T, typename Bus::Config>& data = LoopAccess::template DataOf<SensorlessSmo>(bus);
		data.estimator.Reset();
	}


	// Called when the loop starts again after Stop: the observer and the speed memory start from zero.
	template<typename Bus>
	static constexpr void Restart(Bus& bus) {
		Reset(bus);
	}


	// A tick that does not step the loop clears the same state, so the first finite tick after it starts from zero.
	template<typename Bus>
	static constexpr void Halt(Bus& bus) {
		Reset(bus);
	}
};


}


// The builder method of the sensorless angle. The values are checked here, each with its message, against the range of the number type,
// and the transfer table is built from them and checked (its midpoints are within the interpolation bound).
template<typename Self>
struct SensorlessSmoApi {
	constexpr auto SensorlessSmo(SmoConfig config) const {
		using T = typename Self::ValueType;
		const Self& self = static_cast<const Self&>(*this);
		Require<"FOC: SensorlessSmo needs a number type with a range of at least 6.3">(NumberRange<T>::maxAbs >= 6.3);
		Require<"FOC: SensorlessSmo needs a sample rate of at least 1 Hz">(config.sampleRate >= 1.0);
		Require<"FOC: SensorlessSmo needs a positive voltage base">(config.voltageBase > 0.0);
		Require<"FOC: SensorlessSmo needs a positive current base">(config.currentBase > 0.0);
		Require<"FOC: SensorlessSmo needs a positive stator resistance">(config.resistance > 0.0);
		Require<"FOC: SensorlessSmo needs a positive stator inductance">(config.inductance > 0.0);
		Require<"FOC: SensorlessSmo needs a positive sliding gain">(config.slidingGain > 0.0);
		Require<"FOC: SensorlessSmo needs a filter gain in (0, 1]">(config.filterGain > 0.0 && config.filterGain <= 1.0);
		Require<"FOC: SensorlessSmo needs a positive error limit">(config.errorLimit > 0.0);
		// |z| <= L = 2 Kslide E0, and the back EMF squares sum to at most 2 L^2 (see the header).
		double sliding = 2.0 * config.slidingGain * config.errorLimit;
		Require<"FOC: SensorlessSmo's sliding term is beyond the range of the number type">(2.0 * sliding * sliding <= NumberRange<T>::maxAbs);
		// The input gain of the observer, Gsmopos = Vb / (Ib Rs) (1 - exp(-Rs Ts / Ls)) <= Vb Ts / (Ib Ls), since 1 - exp(-x) <= x.
		Require<"FOC: SensorlessSmo's observer gain is beyond the range of the number type">(
			config.voltageBase / (config.currentBase * config.inductance * config.sampleRate) <= NumberRange<T>::maxAbs);
		Require<"FOC: SensorlessSmo needs at least one tick in a speed period">(config.speedRatio >= 1);
		Require<"FOC: a speed period is beyond the range of the number type">(
			static_cast<double>(config.speedRatio) * 0.5 <= NumberRange<T>::maxAbs);
		Require<"FOC: SensorlessSmo needs a positive flux linkage">(config.fluxLinkage > 0.0);
		Require<"FOC: SensorlessSmo needs a converged fraction in (0, 1]">(config.convergedFraction > 0.0 && config.convergedFraction <= 1.0);
		// |T| <= 1/2 (the transfer's DC gain is 1/2, see the header), and the expected back EMF is |T| times the coefficient times w <= 1/2.
		double emf = config.convergedFraction * config.fluxLinkage * 2.0 * std::numbers::pi * config.sampleRate / config.voltageBase;
		Require<"FOC: SensorlessSmo's back EMF coefficient is beyond the range of the number type">(emf * 0.5 <= NumberRange<T>::maxAbs);
		Require<"FOC: SensorlessSmo's top electrical speed must be positive and below half the sample rate">(
			config.topElectricalSpeed > 0.0 && config.topElectricalSpeed < 0.5 * config.sampleRate);

		const SmoExactTable exact = SmoExactTable::Build(config);
		Require<"FOC: SensorlessSmo's transfer table is outside its interpolation bound at a midpoint">(exact.midpointsWithin);

		if constexpr (Self::template Has<Tag::SensorlessSmo>) {
			Require<"FOC: SensorlessSmo is given twice">(false);
			return self;
		} else {
			typename Tag::SensorlessSmo::template Config<T> value;
			value.motor.Rs = static_cast<SetupReal<T>>(config.resistance);
			value.motor.Ls = static_cast<SetupReal<T>>(config.inductance);
			value.motor.Ib = static_cast<SetupReal<T>>(config.currentBase);
			value.motor.Vb = static_cast<SetupReal<T>>(config.voltageBase);
			value.motor.Ts = static_cast<SetupReal<T>>(1.0 / config.sampleRate);
			value.slidingGain = RealFrom<T>(static_cast<SetupReal<T>>(config.slidingGain));
			value.filterGain = RealFrom<T>(static_cast<SetupReal<T>>(config.filterGain));
			value.errorLimit = RealFrom<T>(static_cast<SetupReal<T>>(config.errorLimit));
			value.emfCoefficient = RealFrom<T>(static_cast<SetupReal<T>>(emf));
			value.speedRatio = config.speedRatio;
			value.table = RoundTable<T>(exact);
			return self.template Add<Tag::SensorlessSmo>(value);
		}
	}
};


// The readouts of the sensorless angle.
template<typename Self, typename T>
struct SensorlessSmoRuntime {
	// The speed of the observer's angle in the last speed period, in electrical turns per period of speedRatio ticks (as SpeedLoop's GetSpeed).
	T GetEstimatedSpeed() {
		Self& self = static_cast<Self&>(*this);
		return LoopAccess::template DataOf<Tag::SensorlessSmo>(self).estimator.measure.speed;
	}


	// The uncompensated angle of the last tick, in turns: it lags the electrical angle by -arg T (the observer's transfer).
	T GetObserverAngle() {
		Self& self = static_cast<Self&>(*this);
		return LoopAccess::template DataOf<Tag::SensorlessSmo>(self).estimator.observerAngle;
	}


	// True when the back EMF has met its expected value at the estimated speed for speedRatio ticks in a row.
	bool IsConverged() {
		Self& self = static_cast<Self&>(*this);
		return LoopAccess::template DataOf<Tag::SensorlessSmo>(self).estimator.IsConverged();
	}
};


}
