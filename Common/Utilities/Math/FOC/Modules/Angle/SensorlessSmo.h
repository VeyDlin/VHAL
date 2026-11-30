#pragma once
#include <Utilities/CompileTime/Require.h>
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
// observer's angle is the angle of e, atan2(-e_alpha, e_beta).
//
// Plant. The stator current of the PMSM over one tick, with the back EMF E(t) rotating at the electrical speed W (rad/s) and the
// voltage v held in the stator frame, is the exact zero-order-hold equivalent
//   i(k) = F i(k-1) + G (v(k) - c E(k-1)),   c = R (Q - F) / ((R + j W L) (1 - F)),   Q = exp(j 2 pi w),   w = W Ts / (2 pi)
// (the integral of the rotating phasor e^{j W s} with the current's decay over the tick: c tends to 1 as W tends to 0). Complex
// phasors: each stationary pair (alpha, beta) is X = beta - j alpha; then the EMF (-E sin theta, E cos theta) is E e^{j theta}, and the
// observer's angle is the phase of its e.
//
// Transfer. In the boundary layer (|err| < E0, so z is linear in the error) the steady state of the two equations at a phasor
// amplitude E is
//   T(Q) = e / E = c K Q D G / ((Q - F)(Q - 1 + K) + G D ((1 + K) Q - (1 - K))).
// Its limit for large D is K c Q / ((1 + K) Q - (1 - K)), a DC gain of K / (2 K) = 1/2 at w = 0 (not the filter alone). The phase of T
// is the lag of the observer's angle (the uncompensated angle lags the electrical angle by -arg T). The check against the code is in
// TestLoopSensorless.cpp (TransferChecks): the estimator fed the discrete plant with a rotating EMF agrees with T to 1e-14 in double.
//
// Boundary layer. The steady error amplitude is |err| = |c| |E| G |Q - 1 + K| / |den|, with den the denominator of T. The linear model
// holds while |err| < E0 on every sample, which is the sufficient condition |E| < E0 |den| / (|c| G |Q - 1 + K|), in per unit of Vb.
// Above it the sliding term saturates and the transfer does not apply: that configuration is outside the model.
//
// Compensation. The module adds -arg T / (2 pi) (turns) to the observer's angle and wraps it with Fraction. T depends on the speed only,
// so it is computed once per speed period, from the speed estimate of the period (the speed of the observer's angle, SpeedMeasure). The
// cost of the retune is two complex products, two complex quotients (the transfer and the plant's factor), one atan2, one square root,
// and one sine and one cosine: a few dozen setup-type operations per period. The per-tick cost is one addition and one Fraction, plus
// the IsConverged test (one square root, one division and a few comparisons per tick).
//
// IsConverged. The back EMF magnitude |e| (per unit of Vb) against the expected |e| = convergedFraction |T| psi W / Vb, held for
// speedRatio ticks: the transfer's magnitude |T| is retuned with the phase.
//
// The setup values are in SetupReal<T> (SlidingModeObserver.h). The compensated angle is the loop's angle; the uncompensated one is a
// readout.
namespace FOC {


// The build-time values of the sensorless angle, in SI units except where said. Each value is checked by the builder.
struct SmoConfig {
	double sampleRate = 0;        // Hz, the rate of the ticks (Ts = 1 / sampleRate), at least 1
	double voltageBase = 0;       // Vb, volts that 1.0 per unit of vd and vq means (the nominal bus)
	double currentBase = 0;       // Ib, amperes that 1.0 per unit of the sensed current means
	double resistance = 0;        // Rs, ohm, positive
	double inductance = 0;        // Ls, henry, positive
	double slidingGain = 0;       // Kslide, per unit, positive
	double filterGain = 0;        // Kslf, in (0, 1]: the bandwidth of the back EMF filter
	double errorLimit = 0;        // E0, per unit, positive: the saturation of the current error
	double fluxLinkage = 0;       // psi, volt seconds (Wb), positive: used by IsConverged
	double convergedFraction = 0; // in (0, 1]: the fraction of the expected back EMF that IsConverged needs
	uint32 speedRatio = 0;        // ticks in a speed period, at least 1
};


// A complex value of the setup type, for the transfer of the observer (computed once per speed period).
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


// The per-tick computation of the sensorless angle, on its own so that the tests can drive it with given inputs. Its public fields are
// the observer, the speed measure and the configuration of the estimate; the module's Step calls Resolve.
template<RealType T> requires RangeAtLeast<T, 6.3>
struct SensorlessEstimator {
	SlidingModeObserver<T> observer;                              // the observer: constants, gains and state
	SpeedMeasure<T> measure;                                      // the speed of the observer's angle, in turns per period of speedRatio ticks
	typename SlidingModeObserver<T>::MotorParameters motor;       // the motor values the transfer of the observer uses
	uint32 speedRatio = 1;                                        // ticks in a speed period
	T emfCoefficient = T(0);                                      // convergedFraction psi 2 pi fs / Vb, per unit of Vb per turn per tick
	T lagTurns = T(0);                                            // -arg T / (2 pi) at the speed of the last period: added to the angle
	T transferMagnitude = T(0);                                   // |T| at the speed of the last period
	uint32 convergedTicks = 0;                                    // consecutive ticks in which the back EMF met its expected value
	T observerAngle = T(0);                                       // the uncompensated angle of the last tick, in turns


	// One tick. vd and vq are the dq voltage of the last period, applied at thetaApplied (the angle of that period); iAlpha and iBeta are
	// the stationary currents of this tick. Returns the compensated angle, in [0, 1).
	template<bool LibraryTrig>
	T Resolve(T vd, T vq, T thetaApplied, T iAlpha, T iBeta) {
		T vAlpha = T(0);
		T vBeta = T(0);
		InversePark<T, LibraryTrig>(vd, vq, thetaApplied, vAlpha, vBeta);

		observer.Set(vAlpha, vBeta, iAlpha, iBeta).Resolve();
		observerAngle = observer.Get().theta;
		if (measure.Measure(observerAngle, speedRatio)) {
			Retune<LibraryTrig>();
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


	// The transfer T at the speed of the period that has just ended: the lag (-arg T / 2 pi, turns) and |T|. In the setup type, so an
	// IQ loop computes it in float (SetupReal): the values are per unit and of order one.
	template<bool LibraryTrig>
	void Retune() {
		using R = SetupReal<T>;
		const R turnsPerTick = static_cast<R>(measure.speed) / static_cast<R>(speedRatio);
		const R cosW = TurnTrig::Cos<R, LibraryTrig>(turnsPerTick);
		const R sinW = TurnTrig::Sin<R, LibraryTrig>(turnsPerTick);
		const R f = static_cast<R>(observer.constants.Fsmopos);
		const R g = static_cast<R>(observer.constants.Gsmopos);
		const R k = static_cast<R>(observer.Kslf);
		const R d = R(2) * static_cast<R>(observer.Kslide);
		const R rs = motor.Rs;
		const R ls = motor.Ls;
		// 1 - F as -expm1 (the observer's form of G), so that c G is free of the cancellation of 1 - F.
		const R oneMinusF = -std::expm1(-(rs / ls) * motor.Ts);

		// W L with W = 2 pi w / Ts: the electrical speed of the period times the inductance.
		const R twoPi = R(2 * std::numbers::pi);
		const R omegaL = twoPi * turnsPerTick / motor.Ts * ls;

		const SmoComplex<R> q{cosW, sinW};
		const SmoComplex<R> qMinusF{cosW - f, sinW};
		const SmoComplex<R> qMinusOnePlusK{cosW - R(1) + k, sinW};
		// The denominator of T: (Q - F)(Q - 1 + K) + G D ((1 + K) Q - (1 - K)).
		const R bCos = g * d * ((R(1) + k) * cosW - (R(1) - k));
		const R bSin = g * d * (R(1) + k) * sinW;
		const SmoComplex<R> denominator = SmoComplex<R>::Sum(SmoComplex<R>::Product(qMinusF, qMinusOnePlusK), SmoComplex<R>{bCos, bSin});
		// The plant's factor c = R (Q - F) / ((R + j W L)(1 - F)).
		const SmoComplex<R> scaled{qMinusF.re * rs, qMinusF.im * rs};
		const SmoComplex<R> factor = SmoComplex<R>::Quotient(scaled, SmoComplex<R>{rs * oneMinusF, omegaL * oneMinusF});
		// The numerator c K Q D G.
		const R numeratorScale = k * d * g;
		const SmoComplex<R> numerator = SmoComplex<R>::Product(factor, SmoComplex<R>{q.re * numeratorScale, q.im * numeratorScale});
		const SmoComplex<R> transfer = SmoComplex<R>::Quotient(numerator, denominator);

		constexpr R inverseTwoPi = R(std::numbers::inv_pi / 2);
		const R phase = Atan2<R>(transfer.im, transfer.re);
		const R magnitude = SquareRoot(transfer.re * transfer.re + transfer.im * transfer.im);
		lagTurns = RealFrom<T>(-phase * inverseTwoPi);
		transferMagnitude = RealFrom<T>(magnitude);
	}
};


namespace Tag {


struct SensorlessSmo;


}


// The builder method of the sensorless angle.
template<typename Self>
struct SensorlessSmoApi;


// The run-time setters and readouts of the sensorless angle.
template<typename Self, typename T>
struct SensorlessSmoRuntime;


namespace Tag {


struct SensorlessSmo : ModuleTag<Role::angleSource, SensorlessSmo> {
	// The build-time values: the observer's motor values in SetupReal, its gains and error limit, the back EMF coefficient and the speed ratio.
	template<RealType T>
	struct Config {
		typename SlidingModeObserver<T>::MotorParameters motor;
		T slidingGain = T(0);
		T filterGain = T(0);
		T errorLimit = T(0);
		T emfCoefficient = T(0);
		uint32 speedRatio = 1;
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
		data.estimator.motor = config.motor;
		data.estimator.emfCoefficient = config.emfCoefficient;
		data.estimator.speedRatio = config.speedRatio;
	}


	// The dq voltage of the last period, at the last angle, and the stationary currents of this tick (CurrentSense, which runs first).
	template<typename Chain, typename Bus>
	static constexpr void Step(const Chain&, LoopState<typename Chain::ValueType>& state, Bus& bus) {
		using T = typename Chain::ValueType;
		constexpr bool libraryTrig = Chain::template Has<Tag::LibraryTrig>;
		Data<T, Chain>& data = LoopAccess::template DataOf<SensorlessSmo>(bus);
		const typename Tag::CurrentSense::template Data<T, Chain>& sense = LoopAccess::template DataOf<Tag::CurrentSense>(bus);
		state.theta = data.estimator.template Resolve<libraryTrig>(state.vd, state.vq, state.theta, sense.alpha, sense.beta);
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


// The builder method of the sensorless angle. The values are checked here, each with its message, against the range of the number type.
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
			return self.template Add<Tag::SensorlessSmo>(value);
		}
	}
};


// The run-time values of the sensorless angle. The gains are the observer's; a refused value keeps the previous one. A changed gain
// takes effect in the transfer at the next speed period.
template<typename Self, typename T>
struct SensorlessSmoRuntime {
	// The sliding gain Kslide. A NaN, infinite or non-positive value is invalidParameter; a value whose sliding term leaves the range
	// of the number type (2 L^2 with L = 2 Kslide E0) is outOfRange.
	template<typename F>
	requires PID::SetterValue<F, T>
	ResultStatus SetSlidingGain(F value) {
		if (value - value != F(0) || !(value > F(0))) {
			return ResultStatus::invalidParameter;
		}
		if (!PID::ValueFits<T>(value)) {
			return ResultStatus::outOfRange;
		}
		Self& self = static_cast<Self&>(*this);
		Tag::SensorlessSmo::Data<T, typename Self::Config>& data = LoopAccess::template DataOf<Tag::SensorlessSmo>(self);
		T candidate = PID::ToNumber<T>(value);
		double sliding = 2.0 * RealValue(candidate) * RealValue(data.estimator.observer.E0);
		if (2.0 * sliding * sliding > NumberRange<T>::maxAbs) {
			return ResultStatus::outOfRange;
		}
		data.estimator.observer.Kslide = candidate;
		return ResultStatus::ok;
	}


	// The filter gain Kslf, in (0, 1]. A value outside it, and NaN, is invalidParameter.
	template<typename F>
	requires PID::SetterValue<F, T>
	ResultStatus SetFilterGain(F value) {
		if (!(value > F(0) && value <= F(1))) {
			return ResultStatus::invalidParameter;
		}
		Self& self = static_cast<Self&>(*this);
		Tag::SensorlessSmo::Data<T, typename Self::Config>& data = LoopAccess::template DataOf<Tag::SensorlessSmo>(self);
		data.estimator.observer.Kslf = PID::ToNumber<T>(value);
		return ResultStatus::ok;
	}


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
