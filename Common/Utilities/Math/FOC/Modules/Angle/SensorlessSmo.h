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
#include <Utilities/Math/SquareRoot.h>
#include <Utilities/Math/Trig.h>
#include <Utilities/Result/ResultStatus.h>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <type_traits>


// Sensorless electrical angle of a PMSM from the sliding mode current observer (SlidingModeObserver.h). The angle source of the loop
// that needs CurrentSense; the torque path is any of the loop's (VoltageMode or CurrentLoop).
//
// A tick (SensorlessEstimator::Resolve), with the voltage of the last period (vd, vq, at the angle thetaApplied of that period):
//   1. the stationary voltage: (valpha, vbeta) = InversePark(vd, vq, thetaApplied);
//   2. the observer with that voltage and the stationary currents of this tick (CurrentSense);
//   3. the speed of the observer's own angle, over speedRatio ticks (SpeedMeasure), in turns per period;
//   4. the lag compensation. The observer's back EMF is the output of the filter e(k+1) = e(k) + K (z(k) - e(k)), whose transfer
//      function is H(z) = K / (1 - (1 - K) z^-1). At the electrical frequency w (radians per tick) its phase is
//      -atan2((1 - K) sin w, 1 - (1 - K) cos w), so the observer's angle lags the electrical angle by
//      phi = atan2((1 - K) sin w, 1 - (1 - K) cos w). The angle is the observer's angle plus phi, in turns, and it is wrapped with Fraction.
//      w is 2 pi times the electrical turns per tick, the speed of step 3 over speedRatio. |w| is at most half a turn per tick (each
//      wrapped difference is), so the denominator is at least K and phi is in (-pi/2, pi/2): the phase is well formed for every
//      K in (0, 1]. For K = 1 there is no lag and no compensation.
//
// The back EMF magnitude is compared with its expected value at the estimated speed, the convergedFraction of psi times the electrical
// angular speed, for the IsConverged readout: |e| Vb >= f psi 2 pi fs |w| (turns per tick), in volts, with fs the sample rate. Per unit
// of Vb, its coefficient is f psi 2 pi fs / Vb (emfCoefficient). The condition held for speedRatio ticks in a row is IsConverged.
//
// The bounds of the observer's values: the sliding term z is 2 Kslide times a saturation of at most E0, so |z| <= L = 2 Kslide E0,
// and the back EMF is a convex combination of the terms, so |e| <= L and the squares of the back EMF fit the type when 2 L^2 does.
// The builder checks that (and the other ranges of the configuration, with a message each).
//
// The setup values are in SetupReal<T> (SlidingModeObserver.h); the observer's constants are computed when the loop is built. The
// loop's angle is the compensated angle; the uncompensated one is a readout.
namespace FOC {


// The build-time values of the sensorless angle, in SI units except where said. Each value is checked by the builder.
struct SmoConfig {
	double sampleRate = 0;       // Hz, the rate of the ticks (Ts = 1 / sampleRate), at least 1
	double voltageBase = 0;      // Vb, volts that 1.0 per unit of vd and vq means (the nominal bus)
	double currentBase = 0;      // Ib, amperes that 1.0 per unit of the sensed current means
	double resistance = 0;       // Rs, ohm, positive
	double inductance = 0;       // Ls, henry, positive
	double slidingGain = 0;      // Kslide, per unit, positive
	double filterGain = 0;       // Kslf, in (0, 1]: the bandwidth of the back EMF filter
	double errorLimit = 0;       // E0, per unit, positive: the saturation of the current error
	double fluxLinkage = 0;      // psi, volt seconds (Wb), positive: used by IsConverged
	double convergedFraction = 0; // in (0, 1]: the fraction of the expected back EMF that IsConverged needs
	uint32 speedRatio = 0;       // ticks in a speed period, at least 1
};


// The per-tick computation of the sensorless angle, on its own so that the tests can drive it with given inputs. Its public fields are
// the observer, the speed measure and the configuration of the estimate; the module's Step calls Resolve.
template<RealType T> requires RangeAtLeast<T, 6.3>
struct SensorlessEstimator {
	SlidingModeObserver<T> observer;     // the observer: constants, gains and state
	SpeedMeasure<T> measure;             // the speed of the observer's angle, in turns per period of speedRatio ticks
	uint32 speedRatio = 1;               // ticks in a speed period
	T emfCoefficient = T(0);             // convergedFraction psi 2 pi fs / Vb: the expected back EMF per turn per tick, per unit of Vb
	uint32 convergedTicks = 0;           // consecutive ticks in which the back EMF met its expected value, at most speedRatio
	T observerAngle = T(0);              // the uncompensated angle of the last tick, in turns


	// One tick. vd and vq are the dq voltage of the last period, applied at thetaApplied (the angle of that period); iAlpha and iBeta are
	// the stationary currents of this tick. Returns the compensated angle, in [0, 1).
	template<bool LibraryTrig>
	T Resolve(T vd, T vq, T thetaApplied, T iAlpha, T iBeta) {
		T vAlpha = T(0);
		T vBeta = T(0);
		InversePark<T, LibraryTrig>(vd, vq, thetaApplied, vAlpha, vBeta);

		observer.Set(vAlpha, vBeta, iAlpha, iBeta).Resolve();
		observerAngle = observer.Get().theta;
		measure.Measure(observerAngle, speedRatio);

		// The electrical turns per tick from the held speed, and the phase of the filter at that frequency.
		T turnsPerTick = measure.speed / speedRatio;
		T sinW = TurnTrig::Sin<T, LibraryTrig>(turnsPerTick);
		T cosW = TurnTrig::Cos<T, LibraryTrig>(turnsPerTick);
		T keep = T(1) - observer.Kslf;
		T phaseRadians = T(0);
		if constexpr (IQType<T>) {
			phaseRadians = atan2(keep * sinW, T(1) - keep * cosW);
		} else {
			phaseRadians = Atan2(keep * sinW, T(1) - keep * cosW);
		}
		constexpr T inverseTwoPi = T(std::numbers::inv_pi / 2);
		T lag = phaseRadians * inverseTwoPi;

		// The back EMF against its expected value at the held speed. A zero speed expects no back EMF, so it never counts as converged.
		typename SlidingModeObserver<T>::BackEmf emf = observer.GetBackEmf();
		T radicand = emf.alpha * emf.alpha + emf.beta * emf.beta;
		T magnitude = T(0);
		if constexpr (IQType<T>) {
			magnitude = sqrt(radicand);
		} else {
			magnitude = SquareRoot(radicand);
		}
		T rate = turnsPerTick < T(0) ? -turnsPerTick : turnsPerTick;
		T expected = emfCoefficient * rate;
		bool held = expected > T(0) && magnitude >= expected;
		if (!held) {
			convergedTicks = 0;
		} else if (convergedTicks < speedRatio) {
			convergedTicks++;
		}

		return Tag::AbsoluteSensor::Fraction<T>(observerAngle + lag);
	}


	bool IsConverged() const {
		return convergedTicks >= speedRatio;
	}


	// The observer and the speed memory back to their reset values, the same for every stop, start and halt.
	void Reset() {
		observer.Reset();
		measure.Reset();
		convergedTicks = 0;
		observerAngle = T(0);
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
		// The expected back EMF per turn per tick is at most 1/2 of the coefficient (a wrapped difference is at most half a turn).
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


// The run-time values of the sensorless angle. The gains are the observer's; a refused value keeps the previous one.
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


	// The uncompensated angle of the last tick, in turns: it lags the electrical angle by the observer's filter phase.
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
