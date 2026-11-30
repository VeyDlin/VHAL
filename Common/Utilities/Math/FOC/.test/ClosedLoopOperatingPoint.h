#pragma once
#include "ClosedLoopModel.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <vector>


// The linearized model of the closed loop at the field weakening operating point. The loop is the speed PI over the current PI pair
// with the decoupling and the field weakening, the plant is the dq model with the rotor, and the point is 1.25 times the base speed of
// the voltage limit, with zero load torque: the speed at its reference, iq zero, id at the field weakening bound, and the dq voltages the
// plant needs with its resistance. Every quantity of the model is a deviation from that equilibrium (the equilibrium is computed from the
// equations in the constants below, before any run).
//
// The model is linear in the deviations. Its terms are the plant's linear part (the matrix J of the equilibrium, held exactly over a tick),
// the loop's PI controllers and speed sum (as the library computes them), and the linear part of the decoupling and of the field weakening
// bound. The equilibrium has id = -psi/L + (V/w)/L, so the d current is not zero, and the plant's coupling terms p w id and p w iq are linear
// in the deviations about this point (their linear parts are in J and in the decoupling's linear part). The products of two deviations are
// the second-order terms:
//   plant:       p dw diq in the d equation, -p dw did in the q equation (dw the electrical speed deviation);
//   decoupling:  -crossD ds diq in the d voltage, crossQd ds did in the q voltage (ds the electrical turns of the tick's deviation);
//   field weakening: the bound idHigh(s, iq) = centre + sqrt((limit/s)^2 - (crossD iq)^2) crossQd^-1 is nonlinear in s and iq. Its linear part
//     in s is the slope fwSlope; its iq dependence starts at second order (the derivative in iq is zero at iq = 0).
// The two cross products of the plant and of the decoupling cancel at the tick level: the decoupling takes the angle change of the previous
// tick, the plant integrates the cross product over the tick. Their difference is O(Ts^2) (the residual terms of ComputeOpSizes), so it is bounded
// by the tick's derivatives and not by the products themselves, whose sum over a tick is of order Ts times their size.
//
// The error of a run against the model is, for each output o, the sum over the earlier ticks j of each term's size times the response of o
// at tick k to a unit term injected at tick j (the channels of OpChannel). The response of a channel depends on the tick only through the
// phase of the speed loop (the model is periodic with speedRatio ticks), so the responses are built for each phase (BuildOpTable) and the
// row sums of the table are the sums over all earlier ticks of the same phase. The sizes depend on the magnitudes of the run, which are the
// model's envelope plus the bounds (the induction of SolveOpBounds). The derivative bounds used by the residual terms come from the plant's
// equations and the same magnitudes.
namespace ClosedLoop {
namespace Operating {


// The voltage limit the loops hold in float and double (the float 0.4, as a double), per unit of the bus.
constexpr double limitPU = static_cast<double>(0.4f);
constexpr double limitVolts = limitPU * busVolts;
constexpr double poles = static_cast<double>(polePairs);

// The operating point: 1.25 times the base speed (the speed at which the limit is reached with no resistance), at zero torque.
constexpr double electricalSpeed = 1.25 * limitVolts / flux;
constexpr double mechanicalSpeed = electricalSpeed / poles;
constexpr double turnsPerTick = electricalSpeed * tickTime / (2.0 * pi);
constexpr double turnsPerPeriod = electricalSpeed * speedPeriod / (2.0 * pi);

// The ellipse at the operating point: (L id + psi)^2 = (limit / w)^2 - (L iq)^2 with iq = 0, so L id + psi is the radius, and the voltages
// are the stator drop R id on d and w (L id + psi) = limit on q.
constexpr double radiusVolts = limitVolts / electricalSpeed;
constexpr double idEquilibrium = (radiusVolts - flux) / inductance;
constexpr double vdEquilibrium = resistance * idEquilibrium;
constexpr double vqEquilibrium = electricalSpeed * (inductance * idEquilibrium + flux);

// The decoupling coefficients of the loop (per unit of the bus, and per turn of a tick), as Decoupling builds them.
constexpr double crossD = 2.0 * pi * tickRate * (inductance * currentBase) / busVolts;
constexpr double crossQd = 2.0 * pi * tickRate * (inductance * currentBase) / busVolts;
constexpr double crossPsi = 2.0 * pi * tickRate * flux / busVolts;
constexpr double invQd = 1.0 / crossQd;
constexpr double idPUEquilibrium = idEquilibrium / currentBase;
constexpr double qCoefficient = crossQd * idPUEquilibrium + crossPsi;
// The slope of the d bound in A per electrical turn of a tick, at iq = 0: CB times d/ds (-limit invQd / s).
constexpr double fwSlope = -currentBase * limitPU * invQd / (turnsPerTick * turnsPerTick);


// The model's outputs, the state's deviations at the start of a tick (id, iq, omega, theta) and the tick's own values (turns, the voltages
// applied, and the q reference of the tick, after the speed loop).
enum OpOutput : std::size_t {
	opOutId = 0,
	opOutIq,
	opOutOmega,
	opOutTheta,
	opOutTurns,
	opOutVd,
	opOutVq,
	opOutIqRef,
	opOutputCount
};


// The channels: an additive term of a tick, in the unit named in its comment.
enum OpChannel : std::size_t {
	opChMeasId = 0,   // the measured d current, A
	opChMeasIq,       // the measured q current, A
	opChMeasAngle,    // the measured electrical angle, turns
	opChSum,          // the speed sum at a period's end, turns
	opChRef,          // the speed reference of a period's end, turns
	opChIntW,         // the speed integrator update at a period's end, per unit
	opChOutW,         // the speed output at a period's end, per unit
	opChIntD,         // the d integrator's update, per unit
	opChIntQ,         // the q integrator's update, per unit
	opChErrD,         // the d error, per unit
	opChErrQ,         // the q error, per unit
	opChVd,           // the d voltage sum (decoupling included), per unit
	opChVq,           // the q voltage sum (decoupling included), per unit
	opChFw,           // the d bound: its rounding, its limit and centre, and its second-order remainder, A
	opChEndId,        // the d current after the tick's hold: the plant's residual, the RK error, A
	opChEndIq,        // the q current after the tick's hold, A
	opChEndOmega,     // the speed after the hold: the RK error, rad/s
	opChEndTheta,     // the angle after the hold: the RK error, turns
	opChInitIntD,     // the d integrator at the start (its rounding when set), per unit, tick 0 only
	opChInitPrev,     // the previous angle at the start (its rounding when set), turns, tick 0 only
	opChannelCount
};


using OpOutputs = std::array<double, opOutputCount>;
using OpChannels = std::array<double, opChannelCount>;
using Mat4 = std::array<std::array<double, 4>, 4>;
using Mat6 = std::array<std::array<double, 6>, 6>;


// The state of the model: deviations. id and iq in A, omega in rad/s (mechanical), theta in electrical turns, the integrators in per unit,
// the period sum in electrical turns, the previous measured angle in electrical turns, and the q reference in per unit.
struct OpState {
	double id = 0.0;
	double iq = 0.0;
	double omega = 0.0;
	double theta = 0.0;
	double intD = 0.0;
	double intQ = 0.0;
	double intW = 0.0;
	double sum = 0.0;
	double prev = 0.0;
	double iqRef = 0.0;
};


// The loop's gains as the model takes them, and the plant's exact hold over one tick (Phi and Gamma from the augmented matrix exponential
// of the equilibrium's linear part, the voltages held over the tick), with the bounds of its series and of the Runge-Kutta step.
struct OpGains {
	double kpI = 0.0;
	double kiIS = 0.0;
	double kpW = 0.0;
	double kiWS = 0.0;
};


struct OpPlant {
	Mat4 phi{};
	std::array<std::array<double, 2>, 4> gamma{};
	// The Runge-Kutta step of the plant's four substeps is P(hJ)^4 with the degree-four polynomial P, which is exact for the linear part; its
	// difference from the exact flow is sum over n >= 5 of d_n (Ts J)^n, bounded entrywise by rk (|J| powers) plus a tail.
	Mat4 rk{};
	double rkTail = 0.0;
	double seriesTail = 0.0;
	double normJ = 0.0;
	double expJ = 0.0;
	double rkNonlinear = 0.0;
};


// The arithmetic of a run: a float or double rounds each operation to its unit roundoff relative to its value; an IQ<24, 64> rounds each
// operation to half an LSB of Q24 (absolute, per unit). The angle of a measurement is rounded by the electrical product (turns); the speed
// reference of an IQ run is truncated to one LSB per period; limitOffset is the difference between the limit the loop holds and limitPU.
struct OpArithmetic {
	bool relative = true;
	double roundoff = 0.0;
	double angleTurns = 0.0;
	double referenceTurns = 0.0;
	double limitOffset = 0.0;
};


// The magnitudes of the outputs of a run: the model's envelope plus the bounds.
using OpMagnitudes = std::array<double, opOutputCount>;


// The Taylor polynomial of the Runge-Kutta step: P(w) = sum_{k<=4} w^k / k!, applied with w = Ts J / 4 four times (the four substeps).
inline std::array<double, 17> RungeKuttaSquared() {
	std::array<double, 5> poly{};
	double factorial = 1.0;
	double fourPower = 1.0;
	for (std::size_t k = 0; k < 5; k++) {
		if (k > 0) {
			factorial *= static_cast<double>(k);
			fourPower *= 4.0;
		}
		poly[k] = 1.0 / (fourPower * factorial);
	}
	std::array<double, 9> square{};
	for (std::size_t a = 0; a < 5; a++) {
		for (std::size_t b = 0; b < 5; b++) {
			square[a + b] += poly[a] * poly[b];
		}
	}
	std::array<double, 17> fourth{};
	for (std::size_t a = 0; a < 9; a++) {
		for (std::size_t b = 0; b < 9; b++) {
			fourth[a + b] += square[a] * square[b];
		}
	}
	return fourth;
}


inline Mat6 Multiply6(const Mat6& a, const Mat6& b) {
	Mat6 product{};
	for (std::size_t row = 0; row < 6; row++) {
		for (std::size_t column = 0; column < 6; column++) {
			for (std::size_t inner = 0; inner < 6; inner++) {
				product[row][column] += a[row][inner] * b[inner][column];
			}
		}
	}
	return product;
}


inline Mat4 Multiply4(const Mat4& a, const Mat4& b) {
	Mat4 product{};
	for (std::size_t row = 0; row < 4; row++) {
		for (std::size_t column = 0; column < 4; column++) {
			for (std::size_t inner = 0; inner < 4; inner++) {
				product[row][column] += a[row][inner] * b[inner][column];
			}
		}
	}
	return product;
}


// The continuous linear part of the plant at the equilibrium, in the states (id, iq, omega (rad/s, mechanical), theta (electrical turns)),
// and its input matrix for (vd, vq) in V.
inline Mat4 LinearPart() {
	const double p = poles;
	const double omegaE = electricalSpeed;
	Mat4 j{};
	j[0][0] = -resistance / inductance;
	j[0][1] = omegaE;
	j[1][0] = -omegaE;
	j[1][1] = -resistance / inductance;
	j[1][2] = -p * radiusVolts / inductance;
	j[2][1] = 1.5 * p * flux / rotorInertia;
	j[3][2] = p / (2.0 * pi);
	return j;
}


inline OpPlant MakeOpPlant() {
	const Mat4 j = LinearPart();
	OpPlant plant;
	Mat6 augmented{};
	for (std::size_t row = 0; row < 4; row++) {
		for (std::size_t column = 0; column < 4; column++) {
			augmented[row][column] = j[row][column] * tickTime;
		}
	}
	augmented[0][4] = tickTime / inductance;
	augmented[1][5] = tickTime / inductance;

	// The exponential of the augmented matrix by its series to order 30; its tail is bounded by the first omitted term times e to the norm.
	Mat6 sum{};
	Mat6 term{};
	for (std::size_t index = 0; index < 6; index++) {
		sum[index][index] = 1.0;
		term[index][index] = 1.0;
	}
	for (std::size_t power = 1; power <= 30; power++) {
		term = Multiply6(term, augmented);
		for (std::size_t row = 0; row < 6; row++) {
			for (std::size_t column = 0; column < 6; column++) {
				term[row][column] /= static_cast<double>(power);
				sum[row][column] += term[row][column];
			}
		}
	}
	for (std::size_t row = 0; row < 4; row++) {
		for (std::size_t column = 0; column < 4; column++) {
			plant.phi[row][column] = sum[row][column];
		}
		plant.gamma[row][0] = sum[row][4];
		plant.gamma[row][1] = sum[row][5];
	}

	double norm = 0.0;
	for (std::size_t row = 0; row < 6; row++) {
		double rowSum = 0.0;
		for (std::size_t column = 0; column < 6; column++) {
			rowSum += std::fabs(augmented[row][column]);
		}
		norm = std::max(norm, rowSum);
	}
	double factorial = 1.0;
	for (std::size_t n = 2; n <= 31; n++) {
		factorial *= static_cast<double>(n);
	}
	plant.seriesTail = std::pow(norm, 31.0) / factorial * std::exp(norm);

	// The Runge-Kutta difference: e^z - P(z/4)^4 = sum_n d_n z^n with z = Ts J, its coefficients d_n = 1/n! - c_n, c_n from the degree-16 polynomial.
	const std::array<double, 17> fourth = RungeKuttaSquared();
	std::array<double, 41> coefficient{};
	double factorialN = 1.0;
	for (std::size_t n = 0; n <= 40; n++) {
		if (n > 0) {
			factorialN *= static_cast<double>(n);
		}
		const double c = n < fourth.size() ? fourth[n] : 0.0;
		coefficient[n] = 1.0 / factorialN - c;
	}

	// |J| (entrywise) times Ts, and its powers: the entrywise bound of |sum_{n>=5} d_n (Ts J)^n x| <= sum_{n>=5} |d_n| (Ts |J|)^n |x|.
	Mat4 absolute{};
	for (std::size_t row = 0; row < 4; row++) {
		for (std::size_t column = 0; column < 4; column++) {
			absolute[row][column] = std::fabs(j[row][column]) * tickTime;
		}
	}
	Mat4 power{};
	for (std::size_t index = 0; index < 4; index++) {
		power[index][index] = 1.0;
	}
	for (std::size_t n = 1; n <= 40; n++) {
		power = Multiply4(power, absolute);
		if (n >= 5) {
			for (std::size_t row = 0; row < 4; row++) {
				for (std::size_t column = 0; column < 4; column++) {
					plant.rk[row][column] += std::fabs(coefficient[n]) * power[row][column];
				}
			}
		}
	}
	double normAbsolute = 0.0;
	for (std::size_t row = 0; row < 4; row++) {
		double rowSum = 0.0;
		for (std::size_t column = 0; column < 4; column++) {
			rowSum += absolute[row][column];
		}
		normAbsolute = std::max(normAbsolute, rowSum);
	}
	// The tail beyond order 40 of the same series: |d_n| <= 1/n! for n > 40, so the tail is at most nu^41 / 41! times e^nu.
	double factorialTail = 1.0;
	for (std::size_t n = 2; n <= 41; n++) {
		factorialTail *= static_cast<double>(n);
	}
	plant.rkTail = std::pow(normAbsolute, 41.0) / factorialTail * std::exp(normAbsolute);
	plant.normJ = 0.0;
	for (std::size_t row = 0; row < 4; row++) {
		double rowSum = 0.0;
		for (std::size_t column = 0; column < 4; column++) {
			rowSum += std::fabs(j[row][column]);
		}
		plant.normJ = std::max(plant.normJ, rowSum);
	}
	plant.expJ = std::exp(plant.normJ * tickTime);
	// The quadrature of the bilinear rate over the four substeps: 4 (h^5 / 2880) lambda^4 e^(lambda Ts) with h = Ts / 4.
	const double h = tickTime / 4.0;
	plant.rkNonlinear = 4.0 * std::pow(h, 5.0) / 2880.0 * std::pow(plant.normJ, 4.0) * plant.expJ;
	return plant;
}


inline OpGains MakeOpGains() {
	OpGains gains;
	gains.kpI = CurrentProportionalGain();
	gains.kiIS = CurrentIntegralStep();
	gains.kpW = SpeedProportionalGain();
	gains.kiWS = SpeedIntegralStep();
	return gains;
}


// One tick of the linear model. The deviations of the state are the run's minus the equilibrium's, so every term that is zero at the
// equilibrium is absent. refStep is the speed reference's change (turns per period), used at the period's end.
inline void OpStep(OpState& x, const OpGains& g, const OpPlant& plant, const OpChannels& c, std::size_t tick, double refStep,
	OpOutputs& out) {
	const bool periodEnd = tick % speedRatio == speedRatio - 1;
	if (tick == 0) {
		x.intD += c[opChInitIntD];
		x.prev += c[opChInitPrev];
	}
	out[opOutId] = x.id;
	out[opOutIq] = x.iq;
	out[opOutOmega] = x.omega;
	out[opOutTheta] = x.theta;

	const double idM = x.id + c[opChMeasId];
	const double iqM = x.iq + c[opChMeasIq];
	const double thetaM = x.theta + c[opChMeasAngle];
	const double s = thetaM - x.prev;

	// The speed loop (SpeedMeasure::Measure and SpeedLoop): the sum over the period includes this tick; at the period's end the controller runs.
	if (periodEnd) {
		const double total = x.sum + s + c[opChSum];
		const double error = refStep + c[opChRef] - total;
		x.intW += g.kiWS * error + c[opChIntW];
		x.iqRef = g.kpW * error + x.intW + c[opChOutW];
		x.sum = 0.0;
	} else {
		x.sum += s;
	}

	// The field weakening bound of the tick (linear in the tick's turns), the d PI, and the decoupling's linear part (iq measured, iq0 = 0).
	const double idRef = fwSlope * s + c[opChFw];
	const double errorD = (idRef - idM) / currentBase + c[opChErrD];
	x.intD += g.kiIS * errorD + c[opChIntD];
	const double vdPU = g.kpI * errorD + x.intD - crossD * turnsPerTick * (iqM / currentBase) + c[opChVd];

	// The q PI, and the decoupling's linear part: its speed term at the equilibrium's d current, and its turns term at the equilibrium's
	// flux (qCoefficient).
	const double errorQ = x.iqRef - iqM / currentBase + c[opChErrQ];
	x.intQ += g.kiIS * errorQ + c[opChIntQ];
	const double vqPU = g.kpI * errorQ + x.intQ + turnsPerTick * crossQd * (idM / currentBase) + qCoefficient * s + c[opChVq];

	const double vd = busVolts * vdPU;
	const double vq = busVolts * vqPU;
	out[opOutTurns] = s;
	out[opOutVd] = vd;
	out[opOutVq] = vq;
	out[opOutIqRef] = currentBase * x.iqRef;

	// The plant over the tick: the exact hold of the linear part with the voltages applied, and the terms at its end.
	const double nextId = plant.phi[0][0] * x.id + plant.phi[0][1] * x.iq + plant.phi[0][2] * x.omega + plant.phi[0][3] * x.theta
		+ plant.gamma[0][0] * vd + plant.gamma[0][1] * vq + c[opChEndId];
	const double nextIq = plant.phi[1][0] * x.id + plant.phi[1][1] * x.iq + plant.phi[1][2] * x.omega + plant.phi[1][3] * x.theta
		+ plant.gamma[1][0] * vd + plant.gamma[1][1] * vq + c[opChEndIq];
	const double nextOmega = plant.phi[2][0] * x.id + plant.phi[2][1] * x.iq + plant.phi[2][2] * x.omega + plant.phi[2][3] * x.theta
		+ plant.gamma[2][0] * vd + plant.gamma[2][1] * vq + c[opChEndOmega];
	const double nextTheta = plant.phi[3][0] * x.id + plant.phi[3][1] * x.iq + plant.phi[3][2] * x.omega + plant.phi[3][3] * x.theta
		+ plant.gamma[3][0] * vd + plant.gamma[3][1] * vq + c[opChEndTheta];
	x.id = nextId;
	x.iq = nextIq;
	x.omega = nextOmega;
	x.theta = nextTheta;
	x.prev = thetaM;
}


// The model's run over the ticks, with the speed reference's change from stepTick on.
inline std::vector<OpOutputs> OpTrajectory(const OpGains& g, const OpPlant& plant, double refStep, std::size_t stepTick, std::size_t ticks) {
	std::vector<OpOutputs> trajectory(ticks);
	OpState x;
	const OpChannels none{};
	for (std::size_t tick = 0; tick < ticks; tick++) {
		const double step = tick >= stepTick ? refStep : 0.0;
		OpStep(x, g, plant, none, tick, step, trajectory[tick]);
	}
	return trajectory;
}


// The envelope: the largest magnitude of each output over a run of the model.
inline OpMagnitudes OpEnvelope(const std::vector<OpOutputs>& trajectory) {
	OpMagnitudes envelope{};
	for (const OpOutputs& outputs : trajectory) {
		for (std::size_t output = 0; output < opOutputCount; output++) {
			envelope[output] = std::max(envelope[output], std::fabs(outputs[output]));
		}
	}
	return envelope;
}


// The responses of the model to a unit term of each channel. rowSum[o][c][k] is the sum over every earlier tick j <= k of the absolute
// response of output o at tick k to a unit term of channel c at tick j; gain[o][c] is its largest value over the run. A channel that acts at
// tick 0 only (the initial states) has a response for j = 0 alone.
struct OpTable {
	std::vector<std::vector<std::vector<double>>> rowSum;
	std::array<std::array<double, opChannelCount>, opOutputCount> gain{};
	std::size_t ticks = 0;
};


inline OpTable BuildOpTable(const OpGains& g, const OpPlant& plant, std::size_t ticks) {
	OpTable table;
	table.ticks = ticks;
	table.rowSum.assign(opOutputCount, std::vector<std::vector<double>>(opChannelCount, std::vector<double>(ticks, 0.0)));
	std::vector<OpOutputs> response(ticks);
	for (std::size_t channel = 0; channel < opChannelCount; channel++) {
		const bool initial = channel == opChInitIntD || channel == opChInitPrev;
		const std::size_t phases = initial ? 1 : speedRatio;
		for (std::size_t phase = 0; phase < phases; phase++) {
			OpState x;
			OpChannels impulse{};
			impulse[channel] = 1.0;
			for (std::size_t tick = 0; tick < ticks; tick++) {
				OpChannels term{};
				if (tick == phase) {
					term = impulse;
				}
				OpStep(x, g, plant, term, tick, 0.0, response[tick]);
			}
			if (initial) {
				for (std::size_t output = 0; output < opOutputCount; output++) {
					for (std::size_t tick = 0; tick < ticks; tick++) {
						table.rowSum[output][channel][tick] = std::fabs(response[tick][output]);
					}
				}
				continue;
			}
			// The responses of this phase at lag l: impulses at phase + m speedRatio have the same responses at the same lags, so the sum over
			// those impulses at lag l is the cumulative sum over lags l, l - speedRatio, ...
			for (std::size_t output = 0; output < opOutputCount; output++) {
				std::vector<double> cumulative(ticks - phase, 0.0);
				for (std::size_t lag = 0; lag + phase < ticks; lag++) {
					const double magnitude = std::fabs(response[phase + lag][output]);
					cumulative[lag] = magnitude + (lag >= speedRatio ? cumulative[lag - speedRatio] : 0.0);
					table.rowSum[output][channel][phase + lag] += cumulative[lag];
				}
			}
		}
	}
	for (std::size_t output = 0; output < opOutputCount; output++) {
		for (std::size_t channel = 0; channel < opChannelCount; channel++) {
			table.gain[output][channel] = *std::max_element(table.rowSum[output][channel].begin(), table.rowSum[output][channel].end());
		}
	}
	return table;
}


// The second derivatives of the d bound in per unit, at the corners of the box |s - s0| <= sWidth, |iq| <= qWidth (the derivatives are
// monotone in the distances on the box, so the corners bound them): the largest |F_ss|, |F_sq| and |F_qq|, with F = centre + g invQd and
// g = sqrt(A(s) - B q^2), A = (limitPU / s)^2, B = crossD^2.
inline double FieldWeakeningRemainder(double sWidth, double qWidth) {
	const double a0 = limitPU * limitPU;
	const double b = crossD * crossD;
	double largestSS = 0.0;
	double largestSQ = 0.0;
	double largestQQ = 0.0;
	for (double s : { turnsPerTick - sWidth, turnsPerTick + sWidth }) {
		for (double q : { -qWidth, 0.0, qWidth }) {
			const double aValue = a0 / (s * s);
			const double aFirst = -2.0 * a0 / (s * s * s);
			const double aSecond = 6.0 * a0 / (s * s * s * s);
			const double root = std::sqrt(aValue - b * q * q);
			const double gSS = aSecond / (2.0 * root) - aFirst * aFirst / (4.0 * root * root * root);
			const double gSQ = aFirst * b * q / (2.0 * root * root * root);
			const double gQQ = -b / root - b * b * q * q / (root * root * root);
			largestSS = std::max(largestSS, std::fabs(gSS));
			largestSQ = std::max(largestSQ, std::fabs(gSQ));
			largestQQ = std::max(largestQQ, std::fabs(gQQ));
		}
	}
	// The Taylor remainder of F in (s - s0, q) at the box: half the second derivatives on s and q, and the mixed term once.
	return invQd * (0.5 * largestSS * sWidth * sWidth + largestSQ * sWidth * qWidth + 0.5 * largestQQ * qWidth * qWidth);
}


// The sizes of the channels for the magnitudes of the run and the arithmetic. The rounding of an operation is OperationError: relative to
// its magnitude for a float or double, and a half LSB of Q24 for an IQ. The derivation of each size is given in the header of this file.
struct OpSizes {
	OpChannels channel{};
};


inline double OpOperation(const OpArithmetic& arithmetic, double operations, double magnitude) {
	if (arithmetic.relative) {
		return operations * arithmetic.roundoff * magnitude;
	}
	return operations * arithmetic.roundoff;
}


inline OpSizes ComputeOpSizes(const OpArithmetic& arithmetic, const OpMagnitudes& magnitudes, const OpPlant& plant) {
	const double wd = magnitudes[opOutId];
	const double wq = magnitudes[opOutIq];
	const double wOmega = magnitudes[opOutOmega];
	const double wTurns = magnitudes[opOutTurns];
	const double wIqRef = magnitudes[opOutIqRef];
	const double wVd = magnitudes[opOutVd];
	const double wVq = magnitudes[opOutVq];
	const double wTheta = magnitudes[opOutTheta];
	const double wElectrical = poles * wOmega;
	// The electrical speed's derivative (p times the mechanical one) and the derivatives of the two currents, from the plant's equations with
	// the magnitudes: the q equation's rate has the voltage, the resistive drop and the coupling terms, and so has the d equation's.
	const double omegaDerivative = poles * 1.5 * poles * flux * wq / rotorInertia;
	const double qRate = (wVq + resistance * wq) / inductance + electricalSpeed * wd + std::fabs(radiusVolts) / inductance * wElectrical
		+ wElectrical * wd;
	const double dRate = (wVd + resistance * wd) / inductance + electricalSpeed * wq + wElectrical * wq;
	const double tickLength = tickTime;

	OpSizes sizes;
	OpChannels& c = sizes.channel;
	const double statorPU = (wd + wq) / currentBase;
	if (arithmetic.relative) {
		c[opChMeasId] = currentBase * OpOperation(arithmetic, 4.0, wd / currentBase);
		c[opChMeasIq] = currentBase * OpOperation(arithmetic, 4.0, wq / currentBase);
	} else {
		c[opChMeasId] = currentBase * (9.46 + 4.0 * statorPU) * arithmetic.roundoff;
		c[opChMeasIq] = currentBase * (9.46 + 4.0 * statorPU) * arithmetic.roundoff;
	}
	c[opChMeasAngle] = arithmetic.angleTurns;
	const double sumTurns = turnsPerPeriod + poles * wOmega * speedPeriod / (2.0 * pi);
	c[opChSum] = arithmetic.relative ? OpOperation(arithmetic, 40.0, sumTurns) : 0.0;
	c[opChRef] = arithmetic.relative ? OpOperation(arithmetic, 2.0, turnsPerPeriod) : arithmetic.referenceTurns;
	c[opChIntW] = OpOperation(arithmetic, 2.0, 1.0);
	c[opChOutW] = OpOperation(arithmetic, 3.0, 1.0);
	c[opChIntD] = OpOperation(arithmetic, 2.0, 1.0);
	c[opChIntQ] = OpOperation(arithmetic, 2.0, 1.0);
	c[opChErrD] = OpOperation(arithmetic, 1.0, 1.0);
	c[opChErrQ] = OpOperation(arithmetic, 1.0, 1.0);
	c[opChVd] = arithmetic.relative ? OpOperation(arithmetic, 12.0, 0.5) : 16.33 * arithmetic.roundoff;
	c[opChVq] = arithmetic.relative ? OpOperation(arithmetic, 12.0, 0.5) : 16.33 * arithmetic.roundoff;

	// The d bound: its rounding (ten operations at the bound's magnitude, 2 per unit), the limit the loop holds, and the remainder.
	const double remainder = FieldWeakeningRemainder(wTurns, wIqRef / currentBase);
	c[opChFw] = currentBase * OpOperation(arithmetic, 10.0, 2.0) + currentBase * invQd / turnsPerTick * arithmetic.limitOffset
		+ currentBase * remainder;

	// The residuals of the plant's and the decoupling's cross products over one tick (see the header): the derivatives of the electrical
	// speed and of the currents bound the difference of the two over the tick, and the angle rounding enters the decoupling's speed.
	const double angleRate = 2.0 * pi * tickRate * 2.0 * arithmetic.angleTurns;
	const double spread = 2.0 * tickLength * omegaDerivative + angleRate;
	const double residualD = tickLength * plant.expJ * (spread * wq + wElectrical * tickLength * qRate);
	const double residualQ = tickLength * plant.expJ * (spread * wd + wElectrical * tickLength * dRate);

	// The Runge-Kutta error of the linear part, componentwise, on the magnitudes of the states (id, iq, omega, theta), and the bilinear
	// quadrature; the hold's series adds its tail.
	const double states[4] = { wd, wq, wOmega, wTheta };
	double rk[4] = { 0.0, 0.0, 0.0, 0.0 };
	for (std::size_t row = 0; row < 4; row++) {
		for (std::size_t column = 0; column < 4; column++) {
			rk[row] += (plant.rk[row][column] + plant.rkTail) * states[column];
		}
	}
	const double series = plant.seriesTail * (wd + wq + wOmega + wTheta);
	c[opChEndId] = residualD + rk[0] + plant.rkNonlinear * wElectrical * wq + series;
	c[opChEndIq] = residualQ + rk[1] + plant.rkNonlinear * wElectrical * wd + series;
	c[opChEndOmega] = rk[2] + series;
	c[opChEndTheta] = rk[3] + series;
	c[opChInitIntD] = arithmetic.relative ? OpOperation(arithmetic, 1.0, std::fabs(vdEquilibrium / busVolts)) : arithmetic.roundoff;
	c[opChInitPrev] = arithmetic.angleTurns;
	return sizes;
}


// The bounds of the outputs at tick k: the sum over the channels of the size times the row sum of the table.
inline double OpBoundAt(const OpTable& table, const OpSizes& sizes, std::size_t output, std::size_t tick) {
	double bound = 0.0;
	for (std::size_t channel = 0; channel < opChannelCount; channel++) {
		bound += sizes.channel[channel] * table.rowSum[output][channel][tick];
	}
	return bound;
}


// The least fixed point of the bounds: the magnitudes are the envelope plus the bounds, the sizes are functions of the magnitudes, and the
// bounds are the largest row sums of the sizes. The map is monotone, so the iteration from zero converges to the least bound.
struct OpBounds {
	OpSizes sizes;
	OpMagnitudes bound{};
	OpMagnitudes magnitude{};
};


inline OpBounds SolveOpBounds(const OpTable& table, const OpMagnitudes& envelope, const OpArithmetic& arithmetic, const OpPlant& plant) {
	OpBounds result;
	OpMagnitudes bound{};
	for (std::size_t iteration = 0; iteration < 100000; iteration++) {
		OpMagnitudes magnitude{};
		for (std::size_t output = 0; output < opOutputCount; output++) {
			magnitude[output] = envelope[output] + bound[output];
		}
		const OpSizes sizes = ComputeOpSizes(arithmetic, magnitude, plant);
		OpMagnitudes next{};
		for (std::size_t output = 0; output < opOutputCount; output++) {
			for (std::size_t channel = 0; channel < opChannelCount; channel++) {
				next[output] += table.gain[output][channel] * sizes.channel[channel];
			}
		}
		double change = 0.0;
		for (std::size_t output = 0; output < opOutputCount; output++) {
			change = std::max(change, std::fabs(next[output] - bound[output]));
		}
		bound = next;
		result.sizes = sizes;
		result.magnitude = magnitude;
		if (change <= 1.0e-18) {
			break;
		}
	}
	result.bound = bound;
	return result;
}


}
}
