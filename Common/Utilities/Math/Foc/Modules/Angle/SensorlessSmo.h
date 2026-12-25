#pragma once
#include <Utilities/CompileTime/Require.h>
#include <Utilities/Math/ConstexprMath.h>
#include <Utilities/Math/Foc/LoopBuilder.h>
#include <Utilities/Math/Foc/LoopState.h>
#include <Utilities/Math/Foc/ParkRotation.h>
#include <Utilities/Math/Foc/SlidingModeObserver.h>
#include <Utilities/Math/Foc/SpeedMeasure.h>
#include <Utilities/Math/Foc/Modules/Angle/AbsoluteSensor.h>
#include <Utilities/Math/Foc/Modules/Option/LibraryTrig.h>
#include <Utilities/Math/Foc/Modules/Sensing/CurrentSense.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/IQMath/IQMath.h>
#include <Utilities/Math/IQMath/IQSqrt.h>
#include <Utilities/Math/NumberRange.h>
#include <Utilities/Math/Pid/Controller.h>
#include <Utilities/Math/SquareRoot.h>
#include <Utilities/Math/Trig.h>
#include <Utilities/Math/TurnTrig.h>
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
//   T(Q) = e / E = c K Q D G / den(Q),   den(Q) = (Q - F)(Q - 1 + K) + G D ((1 + K) Q - (1 - K)) = Q^2 + b Q + c0,
//   b = K - 1 - F + G D (1 + K),   c0 = (1 - K)(F - G D)   (a monic quadratic with real coefficients).
// Its limit for large D is K c Q / ((1 + K) Q - (1 - K)). The phase of T is the lag of the observer's angle (the uncompensated angle
// lags the electrical angle by -arg T). The check against the code is in TestLoopSensorless.cpp (TransferChecks): the estimator fed the
// discrete plant with a rotating back EMF agrees with T to 1e-14 in double.
//
// Boundary layer. The steady error amplitude is |err| = |c| |E| G |Q - 1 + K| / |den|. The linear model holds while |err| < E0 on every
// sample, which is the sufficient condition |E| < E0 |den| / (|c| G |Q - 1 + K|), in per unit of Vb. Above it the sliding term saturates
// and the transfer does not apply: that configuration is outside the model.
//
// The transfer table. T depends on the speed and on the gains, and the gains are build-time values, so the lag -arg T / (2 pi) (turns)
// over the speed magnitude |w| from 0 to the top speed is a table, computed at build in double and rounded once to the number type.
// The table has N = transferTableSteps intervals of width h = top / N (turns per tick). The period's retune is an index and a linear
// interpolation between two entries, in the number type; the index is the speed times the reciprocal of the top (a build-time value),
// times the number of intervals. For |w| at
// or above the top the last entry holds. The lag is odd in w (T(-w) is the conjugate of T(w), so arg T is odd).
//
// Second derivative, in closed form. With theta = 2 pi w, alpha = 2 pi fs Ls / Rs (the phase of R + j W Ls is atan(alpha w)), and the
// roots r1, r2 of den, arg T = theta + arg(Q - F) - atan(alpha w) - arg(Q - r1) - arg(Q - r2) + const, Q = exp(i theta). For a point a
// and z = Q, the second derivative of arg(z - a) in w is X_a = (2 pi)^2 Re(-i a z / (z - a)^2), and that of atan(alpha w) is
// A = -2 alpha^3 w / (1 + alpha^2 w^2)^2. Hence lag'' = -(1/2pi)(X_F - A - X_r1 - X_r2), evaluated in double at each point.
//
// Third derivative, per factor. The third derivative of arg(z - a) is (2 pi)^3 Re(-a z (z + a) / (z - a)^3), so it is at most
// (2 pi)^3 |a| (1 + |a|) / (1 - |a|)^3 (|z - a| is at least 1 - |a| on the circle). The third derivative of atan(alpha w) is
// alpha^3 (6u^2 - 2) / (1 + u^2)^3 with u = alpha w, whose magnitude is at most 2 alpha^3 (its extreme values are at u = 0 and u = 1).
// So |lag'''| <= L3 = (1/2pi) (the sum of the three bounds for F, r1 and r2, plus 2 alpha^3).
//
// Supremum of the second derivative. The closed form is evaluated on a grid of G = secondGridPoints + 1 points w_k = k top / G, and M is
// the largest of its magnitudes. A point w within g / 2 of a grid point (g = top / G) differs from it by at most (g/2) L3 (the mean value
// theorem on the third derivative), so sup|lag''| <= M + (g/2) L3 over [0, top].
//
// Interpolation bound (derived). Linear interpolation on an interval of width h errs by at most (h^2 / 8) sup|lag''| on it. The table's
// bound is B = (h^2 / 8) sup|lag''| with h = top / transferTableSteps, and the build refuses a configuration whose B is above
// tableAccuracy (2^-20 turn); the interval count is then fixed, so the table has transferTableSteps + 1 entries of the number type.
// At four interior points per cell the build also checks that the interpolated lag is within B of the exact lag (a sanity check of the
// derivation, not the bound itself).
//
// Minimum magnitude. IsConverged needs a threshold on |T|. The threshold is the least |T| over the sampled range (the grid and four
// interior points per cell), computed at build: a conservative threshold, since it is the smallest value the transfer takes at the
// sampled speeds.
//
// Compensation. The module adds the interpolated lag (turns) to the observer's angle and wraps the sum with Fraction. The table is read
// once per speed period, from the speed of the period that has ended; the magnitude of that speed is kept for the per-tick tests.
//
// IsConverged. The back EMF magnitude |e| (per unit of Vb) against the threshold convergedFraction psi W / Vb times the minimum |T|, held
// for speedRatio ticks. It is true only when the held speed estimate is at least minElectricalSpeed: a DC current with noise and no
// rotation meets the magnitude test, so the speed floor is what keeps a stopped rotor from reading as converged.
//
// The build checks the back-EMF Require with the largest |T| over the sampled range: the expected back EMF is at most that |T| times the
// coefficient times half a turn per tick, and it must fit the number type.
//
// The compensated angle is the loop's angle; the uncompensated one is a readout. The gains are build-time values (SmoConfig): the
// module has no run-time setter for them, since the table depends on them.
namespace Foc {


// The number of intervals of the transfer table over the speed magnitude. The table has one more entry (the top speed).
constexpr uint32 transferTableSteps = 128;


// The points of the grid on which the second derivative of the lag is evaluated for its supremum (SmoExactTable::Build).
constexpr uint32 secondGridPoints = 4096;


// The accuracy of the table: the interpolation bound must be at most this, in turns (2^-20, about 3.4e-4 degree of electrical angle).
constexpr double tableAccuracy = 9.5367431640625e-7;


// Whether the retune's cell is formed in the number type (Locate's first form). The largest intermediate is the scaled position just below
// the number of intervals, so the form holds when the type's range reaches it; a float's range is far beyond it, and an IQ<Q> holds 2^(31-Q),
// which reaches it for Q <= 24. Otherwise the cell is formed from the raw values in int64.
template<RealType T>
constexpr bool LocateInType() {
	return !IQType<T> || NumberRange<T>::maxAbs >= static_cast<double>(transferTableSteps);
}


// The build-time values of the sensorless angle, in SI units except where said. Each value is checked by the builder.
struct SmoConfig {
	double sampleRate = 0;           // Hz, the rate of the ticks (Ts = 1 / sampleRate), at least 1
	double voltageBase = 0;          // Vb, volts that 1.0 per unit of vd and vq means (the nominal bus)
	double currentBase = 0;          // Ib, amperes that 1.0 per unit of the sensed current means
	double resistance = 0;           // Rs, ohm, positive
	double inductance = 0;           // Ls, henry, positive
	double slidingGain = 0;          // Kslide, per unit, positive
	double filterGain = 0;           // Kslf, in (0, 1]: the bandwidth of the back EMF filter
	double errorLimit = 0;           // E0, per unit, positive: the saturation of the current error
	double fluxLinkage = 0;          // psi, volt seconds (Wb), positive: used by IsConverged
	double convergedFraction = 0;    // in (0, 1]: the fraction of the expected back EMF that IsConverged needs
	uint32 speedRatio = 0;           // ticks in a speed period, at least 1
	double topElectricalSpeed = 0;   // electrical turns per second: the transfer table covers the speed magnitude up to it
	double minElectricalSpeed = 0;   // electrical turns per second, above zero and below the top: IsConverged needs the speed at least this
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


// The reciprocal of the top for Locate's first form: a value of the number type.
template<RealType T>
struct InTypeReciprocal {
	T value = T(0);
};


// The reciprocal of the top for Locate's raw form: the integer value 2^shift / top, rounded, with the largest shift that keeps it below
// 2^31 (and at least 7). Its product with a raw rate is the cell's position, so no number type holds the reciprocal and the top speed is
// free of the type's range.
struct RawReciprocal {
	uint32 value = 0;
	uint32 shift = 0;
};


// The transfer table of one loop, in the number type: the lag at the speeds i top / N, the top, the reciprocal of the top (so the retune
// multiplies), the speed floor in turns per tick, and the least |T| over the sampled range.
template<RealType T>
struct SmoTransferTable {
	T topTurnsPerTick = T(0);
	[[no_unique_address]] std::conditional_t<LocateInType<T>(), InTypeReciprocal<T>, RawReciprocal> reciprocal;
	T floorTurnsPerTick = T(0);
	T minimumMagnitude = T(0);
	std::array<T, transferTableSteps + 1> lag{};
};


// The exact table in double, with the bounds and the checks of the build. It is built in constant expressions only.
struct SmoExactTable {
	std::array<double, transferTableSteps + 1> lag{};
	double topTurnsPerTick = 0;
	double floorTurnsPerTick = 0;
	double minimumMagnitude = 0;
	double maximumMagnitude = 0;
	double lagSecondBound = 0;   // sup |lag''| over the speed range, from the roots of the transfer (the header's derivation)
	double lagBound = 0;         // B = h^2 / 8 * lagSecondBound, the interpolation bound of the lag
	bool stable = false;         // the roots of den lie inside the unit circle, and F is in (0, 1)
	bool samplesWithin = false;  // at four interior points per cell the interpolated lag is within B of the exact lag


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


	// The two roots r1, r2 of den(Q) = Q^2 + b Q + c0 (complex conjugates when the discriminant is negative).
	struct RootPair {
		SmoComplex<double> first;
		SmoComplex<double> second;
	};


	static constexpr RootPair Roots(const SmoConfig& config, double f, double g) {
		const double k = config.filterGain;
		const double d = 2.0 * config.slidingGain;
		const double b = k - 1.0 - f + g * d * (1.0 + k);
		const double c = (1.0 - k) * (f - g * d);
		const double discriminant = b * b - 4.0 * c;
		if (discriminant < 0.0) {
			const double imaginary = ConstexprMath::SquareRoot(-discriminant) / 2.0;
			return RootPair{SmoComplex<double>{-b / 2.0, imaginary}, SmoComplex<double>{-b / 2.0, -imaginary}};
		}
		const double real = ConstexprMath::SquareRoot(discriminant) / 2.0;
		return RootPair{SmoComplex<double>{-b / 2.0 + real, 0.0}, SmoComplex<double>{-b / 2.0 - real, 0.0}};
	}


	// The second derivative in w (turns per tick) of arg(z - a) on the unit circle, z = exp(i 2 pi w): (2 pi)^2 Re(-i a z / (z - a)^2).
	static constexpr double PhaseSecond(SmoComplex<double> a, SmoComplex<double> z) {
		constexpr double twoPi = 2.0 * std::numbers::pi;
		const SmoComplex<double> az = SmoComplex<double>::Product(a, z);
		const SmoComplex<double> minusIAz{az.im, -az.re};
		const SmoComplex<double> difference{z.re - a.re, z.im - a.im};
		const SmoComplex<double> squared = SmoComplex<double>::Product(difference, difference);
		return twoPi * twoPi * SmoComplex<double>::Quotient(minusIAz, squared).re;
	}


	// The second derivative of the lag in w (turns per tick) at w, in closed form: lag'' = (1/2pi)(-X_F + A + X_r1 + X_r2), where X_a is
	// PhaseSecond(a) and A = -2 alpha^3 w / (1 + alpha^2 w^2)^2 is the second derivative of atan(alpha w) (the header's derivation).
	static constexpr double SecondDerivativeAt(const SmoConfig& config, double f, double g, double w) {
		constexpr double twoPi = 2.0 * std::numbers::pi;
		const double alpha = twoPi * config.sampleRate * config.inductance / config.resistance;
		const RootPair roots = Roots(config, f, g);
		const double angle = twoPi * w;
		const SmoComplex<double> z{ConstexprMath::Cosine(angle), ConstexprMath::Sine(angle)};
		const double alphaW = alpha * w;
		const double atanSecond = -2.0 * alpha * alpha * alpha * w / ((1.0 + alphaW * alphaW) * (1.0 + alphaW * alphaW));
		const double phaseTerms = -PhaseSecond(SmoComplex<double>{f, 0.0}, z) + PhaseSecond(roots.first, z) + PhaseSecond(roots.second, z);
		return (phaseTerms + atanSecond) / twoPi;
	}


	// The bound L3 of the third derivative of the lag over the range, per factor (the header's derivation).
	static constexpr double ThirdDerivativeBound(const SmoConfig& config, double f, double g) {
		constexpr double twoPi = 2.0 * std::numbers::pi;
		const double alpha = twoPi * config.sampleRate * config.inductance / config.resistance;
		const RootPair roots = Roots(config, f, g);
		const double modulus1 = ConstexprMath::SquareRoot(roots.first.re * roots.first.re + roots.first.im * roots.first.im);
		const double modulus2 = ConstexprMath::SquareRoot(roots.second.re * roots.second.re + roots.second.im * roots.second.im);
		const double bounds = ThirdFactor(f) + ThirdFactor(modulus1) + ThirdFactor(modulus2);
		return (twoPi * twoPi * twoPi * bounds + 2.0 * alpha * alpha * alpha) / twoPi;
	}


	// The factor m (1 + m) / (1 - m)^3 of the third-derivative bound of arg(z - a) for |a| = m < 1.
	static constexpr double ThirdFactor(double m) {
		return m * (1.0 + m) / ((1.0 - m) * (1.0 - m) * (1.0 - m));
	}


	// The supremum of |lag''| over [0, top]: the largest closed-form magnitude on the grid, plus half a grid step times the bound of the
	// third derivative.
	static constexpr double SecondSupremum(const SmoConfig& config, double f, double g) {
		const double top = config.topElectricalSpeed / config.sampleRate;
		const double steps = static_cast<double>(secondGridPoints);
		double largest = 0.0;
		for (uint32 k = 0; k <= secondGridPoints; k++) {
			const double magnitude = Absolute(SecondDerivativeAt(config, f, g, top * static_cast<double>(k) / steps));
			largest = magnitude > largest ? magnitude : largest;
		}
		return largest + top / steps / 2.0 * ThirdDerivativeBound(config, f, g);
	}


	static constexpr SmoExactTable Build(const SmoConfig& config) {
		SmoExactTable table;
		const double oneMinusF = -ConstexprMath::Expm1(-(config.resistance / config.inductance) / config.sampleRate);
		const double f = 1.0 - oneMinusF;
		const double g = config.voltageBase / config.currentBase / config.resistance * oneMinusF;
		const double d = 2.0 * config.slidingGain;
		const double k = config.filterGain;
		const double b = k - 1.0 - f + g * d * (1.0 + k);
		const double c = (1.0 - k) * (f - g * d);
		const double discriminant = b * b - 4.0 * c;
		double largestRoot = 0.0;
		if (discriminant < 0.0) {
			largestRoot = ConstexprMath::SquareRoot(c);
		} else {
			const double root = ConstexprMath::SquareRoot(discriminant);
			const double first = Absolute(-b + root) / 2.0;
			const double second = Absolute(-b - root) / 2.0;
			largestRoot = first > second ? first : second;
		}
		table.stable = oneMinusF > 0.0 && oneMinusF < 1.0 && largestRoot < 1.0;

		table.topTurnsPerTick = config.topElectricalSpeed / config.sampleRate;
		const double step = table.topTurnsPerTick / static_cast<double>(transferTableSteps);
		table.floorTurnsPerTick = config.minElectricalSpeed / config.sampleRate;
		for (uint32 i = 0; i <= transferTableSteps; ++i) {
			table.lag[i] = LagAt(config, step * static_cast<double>(i));
		}

		table.lagSecondBound = table.stable ? SecondSupremum(config, f, g) : 0.0;
		table.lagBound = step * step / 8.0 * table.lagSecondBound;

		// The sampled range: the grid and four interior points per cell. The minimum and the maximum of |T| over it, and the interpolation
		// check at the interior points.
		table.minimumMagnitude = MagnitudeAt(config, 0.0);
		table.maximumMagnitude = table.minimumMagnitude;
		bool within = true;
		for (uint32 i = 0; i <= transferTableSteps; ++i) {
			const double magnitude = MagnitudeAt(config, step * static_cast<double>(i));
			table.minimumMagnitude = magnitude < table.minimumMagnitude ? magnitude : table.minimumMagnitude;
			table.maximumMagnitude = magnitude > table.maximumMagnitude ? magnitude : table.maximumMagnitude;
		}
		for (uint32 i = 0; i < transferTableSteps; ++i) {
			for (uint32 j = 1; j <= 4; ++j) {
				const double fraction = static_cast<double>(j) / 5.0;
				const double point = step * (static_cast<double>(i) + fraction);
				const double magnitude = MagnitudeAt(config, point);
				table.minimumMagnitude = magnitude < table.minimumMagnitude ? magnitude : table.minimumMagnitude;
				table.maximumMagnitude = magnitude > table.maximumMagnitude ? magnitude : table.maximumMagnitude;
				const double interpolated = table.lag[i] + fraction * (table.lag[i + 1] - table.lag[i]);
				within = within && Absolute(LagAt(config, point) - interpolated) <= table.lagBound;
			}
		}
		table.samplesWithin = within;
		return table;
	}
};


// The value of a number of the type as a double (an IQ by its raw value over its one).
template<RealType T>
constexpr double StoredDouble(T value) {
	if constexpr (IQType<T>) {
		return static_cast<double>(value.raw) / static_cast<double>(T::one);
	} else {
		return static_cast<double>(value);
	}
}


// The raw form's integer reciprocal of a top (turns per tick, the stored value): 2^shift / top, rounded, with the largest shift from 7 that
// keeps the value below 2^31. The shift is returned through shift.
constexpr uint32 RawReciprocalOf(double top, uint32& shift) {
	double power = 128.0;
	shift = 7;
	const double limit = 2147483648.0 * top;
	while (power * 2.0 < limit) {
		power *= 2.0;
		shift++;
	}
	return static_cast<uint32>(power / top + 0.5);
}


// The table of the number type: each entry rounded once from the exact table (an IQ takes the nearest raw value of the double). The
// reciprocal of the top is taken from the top the table stores, so that its product with the stored top is one within the rounding of the
// reciprocal alone (ReciprocalChecks in TestLoopSensorless.cpp).
template<RealType T>
constexpr SmoTransferTable<T> RoundTable(const SmoExactTable& exact) {
	SmoTransferTable<T> table;
	table.topTurnsPerTick = RoundOnce<T>(exact.topTurnsPerTick);
	const double storedTop = StoredDouble<T>(table.topTurnsPerTick);
	if constexpr (LocateInType<T>()) {
		table.reciprocal.value = RoundOnce<T>(1.0 / storedTop);
	} else {
		uint32 shift = 0;
		table.reciprocal.value = RawReciprocalOf(storedTop, shift);
		table.reciprocal.shift = shift;
	}
	table.floorTurnsPerTick = RoundOnce<T>(exact.floorTurnsPerTick);
	table.minimumMagnitude = RoundOnce<T>(exact.minimumMagnitude);
	for (uint32 i = 0; i <= transferTableSteps; ++i) {
		table.lag[i] = RoundOnce<T>(exact.lag[i]);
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
	T heldRate = T(0);                                            // |w| of the last period, in turns per tick (the speed's magnitude)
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
		// The expected magnitude at the held speed: convergedFraction psi W / Vb times the least |T| of the table, with W = 2 pi |w| fs.
		T expected = emfCoefficient * table.minimumMagnitude * heldRate;
		bool held = heldRate >= table.floorTurnsPerTick && expected > T(0) && magnitude >= expected;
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
		heldRate = T(0);
	}


	// The cell of a rate below the top: the index of the lower entry and the fraction of the linear interpolation. The position is the
	// rate times the reciprocal of the top, times the number of intervals N = 2^7. An IQ<Q> beyond LocateInType forms it from the raw values: the product of
	// the two raw values is exact in int64 (both are below 2^31, the rate being below the top), and its shift by Q - 7 is the position
	// in raw units of Q, so no intermediate leaves the range of the type whatever Q is. The other types take the product in their own type,
		// whose range holds the largest intermediate (LocateInType).
	// The rounding of the reciprocal (and of the product) can make the position equal the number of intervals for a rate just below
	// the top; the index is then the last interval, and the fraction reaches one there, so the interpolated lag is continuous at the top.
	static void Locate(const SmoTransferTable<T>& table, T rate, uint32& index, T& fraction) {
		static_assert(transferTableSteps == 128, "the index product shifts by 7 bits: the number of intervals is 2^7");
		if constexpr (!LocateInType<T>()) {
			const int64 product = static_cast<int64>(rate.raw) * static_cast<int64>(table.reciprocal.value);
			const int64 position = product >> (table.reciprocal.shift - 7);
			int64 cell = position >> T::q;
			if (cell >= static_cast<int64>(transferTableSteps)) {
				cell = static_cast<int64>(transferTableSteps) - 1;
			}
			index = static_cast<uint32>(cell);
			// A rate at the top rounds its reciprocal, so the exact position can pass the last interval by a raw value: the fraction is
			// held at one, the last entry.
			int64 remainder = position - (cell << T::q);
			if (remainder > (int64(1) << T::q)) {
				remainder = int64(1) << T::q;
			}
			fraction = T::FromRaw(static_cast<int32>(remainder));
		} else {
			const T scaled = (rate * table.reciprocal.value) * static_cast<T>(transferTableSteps / 2) * T(2);
			index = static_cast<uint32>(scaled);
			if (index >= transferTableSteps) {
				index = transferTableSteps - 1;
			}
			fraction = scaled - static_cast<T>(index);
		}
	}


	// The lag at the speed of the period that has just ended, read from the table: the index is the magnitude of the speed times the
	// table's index scale (a multiply), and the lag is interpolated linearly in the number type. The lag is odd in w, so its sign follows
	// the speed. A speed at or above the top takes the last entry. The division by the speed ratio is done here, once per period.
	void Retune(const SmoTransferTable<T>& table) {
		const T turnsPerTick = measure.speed / speedRatio;
		const bool negative = turnsPerTick < T(0);
		const T rate = negative ? -turnsPerTick : turnsPerTick;
		T lag = table.lag[transferTableSteps];
		if (rate < table.topTurnsPerTick) {
			uint32 index = 0;
			T fraction = T(0);
			Locate(table, rate, index, fraction);
			lag = table.lag[index] + fraction * (table.lag[index + 1] - table.lag[index]);
		}
		lagTurns = negative ? -lag : lag;
		heldRate = rate;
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
		typename SlidingModeObserver<T>::MotorParameters motor = {};
		T slidingGain = T(0);
		T filterGain = T(0);
		T errorLimit = T(0);
		T emfCoefficient = T(0);
		uint32 speedRatio = 1;
		SmoTransferTable<T> table = {};
	};


	// The run-time values: the per-tick estimator, which holds the observer and the speed memory.
	template<RealType T, typename Chain>
	struct Data : AngleField<T, Chain::template Has<Tag::Handover>> {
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
		T theta = data.estimator.template Resolve<libraryTrig>(state.vd, state.vq, state.theta, sense.alpha, sense.beta, config.table);
		if constexpr (Chain::template Has<Tag::Handover>) {
			data.angle = theta;
		} else {
			state.theta = theta;
		}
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
// and the transfer table is built from them and checked.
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
		Require<"FOC: SensorlessSmo's top electrical speed must be positive and below half the sample rate">(
			config.topElectricalSpeed > 0.0 && config.topElectricalSpeed < 0.5 * config.sampleRate);
		Require<"FOC: SensorlessSmo's speed floor must be positive and below the top electrical speed">(
			config.minElectricalSpeed > 0.0 && config.minElectricalSpeed < config.topElectricalSpeed);

		const SmoExactTable exact = SmoExactTable::Build(config);
		Require<"FOC: SensorlessSmo's transfer has a pole outside the unit circle">(exact.stable);
		// The reciprocal of the top is a value of the number type only in the first form of Locate; the raw form holds it as an integer.
		if constexpr (LocateInType<T>()) {
			Require<"FOC: SensorlessSmo's reciprocal of the top speed is beyond the range of the number type">(1.0 / StoredDouble<T>(RoundOnce<T>(exact.topTurnsPerTick)) <= NumberRange<T>::maxAbs);
		}
		// With the top at least 2^-24 turn per tick, 2^31 top is at least 2^7, so the shift of the raw form is at least 7 and its value is below 2^31.
		Require<"FOC: SensorlessSmo's top speed is below 2^-24 turn per tick">(exact.topTurnsPerTick >= 5.9604644775390625e-8);
		Require<"FOC: SensorlessSmo's transfer table is outside its interpolation bound at a sample">(exact.samplesWithin);
		Require<"FOC: SensorlessSmo's table interpolation bound is above 2^-20 turn with 128 intervals">(exact.lagBound <= tableAccuracy);
		// The expected back EMF is the coefficient times |T| times |w| <= 1/2, with the largest |T| of the sampled range.
		double emf = config.convergedFraction * config.fluxLinkage * 2.0 * std::numbers::pi * config.sampleRate / config.voltageBase;
		Require<"FOC: SensorlessSmo's back EMF coefficient is beyond the range of the number type">(
			emf * 0.5 * exact.maximumMagnitude <= NumberRange<T>::maxAbs);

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


	// True when the back EMF has met its expected value at the estimated speed, which is at least the speed floor, for speedRatio ticks
	// in a row.
	bool IsConverged() {
		Self& self = static_cast<Self&>(*this);
		return LoopAccess::template DataOf<Tag::SensorlessSmo>(self).estimator.IsConverged();
	}
};


}
