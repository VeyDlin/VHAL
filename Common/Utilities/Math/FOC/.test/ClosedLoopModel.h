#pragma once
#include "ClosedLoopHarness.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <vector>


// The exact discrete model of the closed loops of the harness. It mirrors the library's loop tick by tick, in double, for the q axis with the
// d current taken as zero: the controllers as the library computes them (the positional PI, the decoupling from the loop's own angle samples,
// the speed sum over a period of speedRatio ticks, and the position loop of the cyclic form when it is given), and the q equations of the plant
// over one tick with the voltage and the load torque held, discretized exactly by the matrix exponential of the augmented linear system (Hold).
//
// The model has no neglected term of its own. The terms the simulation has and the model does not are the d-current cross terms of the q
// equation (through the d axis, DAxis), the Runge-Kutta integrator of the plant (Plant::Advance), and the rounding of the number type. Each one
// is an additive term of a tick in a named channel (Channel, DChannel). A run and the model differ by the sum, over the earlier ticks, of each
// term times the impulse response of the output from that channel: ErrorTable holds the l1 row sums of those responses, and SolveBounds turns
// the sizes of the terms into the bounds of the errors, by the induction of the scenario headers.
namespace ClosedLoop {


// The channels where a term enters the q model within a tick, each one additive, in the unit named in its comment.
enum Channel : std::size_t {
	channelCurrent = 0,     // the measured q current, per unit of CurrentBase, read by the current loop
	channelAngle,           // the measured shaft angle, rad, read by the position, the speed sum and the decoupling
	channelSpeedSum,        // the speed sum at a period's end, electrical turns
	channelSpeedIntegral,   // the speed integrator at a period's end, per unit
	channelSpeedOutput,     // the speed controller's output at a period's end, per unit
	channelCurrentIntegral, // the current integrator, per unit, every tick
	channelReference,       // the current error's reference, per unit, every tick
	channelVoltage,         // the q voltage, per unit of the bus, every tick
	channelPlantCurrent,    // the plant's q current after the tick, A
	channelPlantSpeed,      // the plant's speed after the tick, rad/s
	channelPlantAngle,      // the plant's angle after the tick, rad
	channelSpeedReference,  // the speed reference set by the position loop, electrical turns per speed period, at a position period's end
	channelPositionError,   // the position error of the cyclic form, mechanical turns, at a position period's end
	channelCount
};


// The outputs of the q model: its values at the start of a tick.
enum Output : std::size_t {
	outputCurrent = 0,     // A
	outputSpeed,           // rad/s
	outputAngle,           // rad
	outputVoltage,         // per unit of the bus, the voltage applied at the previous tick
	outputCurrentIntegral, // per unit
	outputCount
};


// The channels of the d axis: its current measurement, its integrator and its voltage (per unit), and the current the cross terms of the q
// equation add to it (A, per tick).
enum DChannel : std::size_t {
	dChannelCurrent = 0,
	dChannelIntegral,
	dChannelVoltage,
	dChannelForce,
	dChannelCount
};


// The outputs of the d axis: its current (A), its voltage (per unit) and its integrator (per unit).
enum DOutput : std::size_t {
	dOutputCurrent = 0,
	dOutputVoltage,
	dOutputIntegral,
	dOutputCount
};


using Disturbance = std::array<double, channelCount>;
using Outputs = std::array<double, outputCount>;
using Matrix3 = std::array<std::array<double, 3>, 3>;
using Matrix5 = std::array<std::array<double, 5>, 5>;


inline Matrix5 Multiply5(const Matrix5& a, const Matrix5& b) {
	Matrix5 product{};
	for (std::size_t row = 0; row < 5; row++) {
		for (std::size_t column = 0; column < 5; column++) {
			double sum = 0.0;
			for (std::size_t inner = 0; inner < 5; inner++) {
				sum += a[row][inner] * b[inner][column];
			}
			product[row][column] = sum;
		}
	}
	return product;
}


// The Taylor series of the matrix exponential to the given order.
inline Matrix5 Exponential5(const Matrix5& matrix, std::size_t order) {
	Matrix5 sum{};
	Matrix5 term{};
	for (std::size_t index = 0; index < 5; index++) {
		sum[index][index] = 1.0;
		term[index][index] = 1.0;
	}
	for (std::size_t power = 1; power <= order; power++) {
		term = Multiply5(term, matrix);
		for (std::size_t row = 0; row < 5; row++) {
			for (std::size_t column = 0; column < 5; column++) {
				term[row][column] /= static_cast<double>(power);
				sum[row][column] += term[row][column];
			}
		}
	}
	return sum;
}


// The exact hold of the q plant over one tick. The state is x = (iq, omega, theta) in A, rad/s and rad, with
//   d iq/dt    = (vq - R iq - p psi omega) / L      (the d current is zero here; its cross term is a channel)
//   d omega/dt = (1.5 p psi iq - tau) / J
//   d theta/dt = omega
// The voltage vq (V) and the load torque tau (N m) are held over the tick, so x(Ts) = phi x(0) + voltage vq + torque tau, where phi, voltage
// and torque are the blocks of exp(M Ts) for the augmented matrix M of (x, vq, tau), whose vq and tau have zero derivative. The Taylor series of
// the exponential is taken to order 30; its remainder is at most truncation, the largest absolute row sum of M Ts to the power 31 over 31!,
// times e to that power (about 6e-15 for the set).
struct Hold {
	Matrix3 phi{};
	std::array<double, 3> voltage{};
	std::array<double, 3> torque{};
	double truncation = 0.0;
};


inline Hold MakeHold(double inertia) {
	const double ts = tickTime;
	Matrix5 m{};
	m[0][0] = -resistance / inductance * ts;
	m[0][1] = -static_cast<double>(polePairs) * flux / inductance * ts;
	m[0][3] = ts / inductance;
	m[1][0] = 1.5 * static_cast<double>(polePairs) * flux / inertia * ts;
	m[1][4] = -ts / inertia;
	m[2][1] = ts;
	const Matrix5 e = Exponential5(m, 30);

	Hold hold;
	for (std::size_t row = 0; row < 3; row++) {
		for (std::size_t column = 0; column < 3; column++) {
			hold.phi[row][column] = e[row][column];
		}
		hold.voltage[row] = e[row][3];
		hold.torque[row] = e[row][4];
	}

	double norm = 0.0;
	for (std::size_t row = 0; row < 5; row++) {
		double rowSum = 0.0;
		for (std::size_t column = 0; column < 5; column++) {
			rowSum += std::fabs(m[row][column]);
		}
		norm = std::max(norm, rowSum);
	}
	double factorial = 1.0;
	for (std::size_t n = 2; n <= 31; n++) {
		factorial *= static_cast<double>(n);
	}
	hold.truncation = std::pow(norm, 31.0) / factorial * std::exp(norm);
	return hold;
}


// The gains of the library's loops as the model takes them. The builders take floats, so each gain is the float value; each integral step is
// the integral gain times the period of its controller, as the controller forms it.
inline double CurrentProportionalGain() {
	return static_cast<double>(LoopCurrentProportional());
}


inline double CurrentIntegralStep() {
	return static_cast<double>(LoopCurrentIntegral()) * tickTime;
}


inline double SpeedProportionalGain() {
	return static_cast<double>(LoopSpeedProportional());
}


inline double SpeedIntegralStep() {
	return static_cast<double>(LoopSpeedIntegral()) * speedPeriod;
}


// The decoupling coefficient of the q voltage per turn of the electrical angle, per unit of the bus: 2 pi fs psi / Vbus.
inline double DecouplingPsi() {
	return 2.0 * pi * tickRate * flux / busVolts;
}


// The electrical turns of a mechanical angle in rad.
inline double ElectricalTurns(double mechanicalRadians) {
	return static_cast<double>(polePairs) * mechanicalRadians / (2.0 * pi);
}


// The position loop of the library in its cyclic form over the speed loop: a proportional controller of the cyclic error (the short way
// across the turn), run every ratio ticks, whose output in mechanical turns per second (limited) is the speed reference of the speed loop,
// multiplied by the pole pairs and divided by the speed rate. It has no integrator.
struct QPosition {
	bool enabled = false;
	double gain = 0.0;        // 1/s
	std::uint32_t ratio = 1;  // ticks in a position period
	double reference = 0.0;   // mechanical turns
	double limit = 0.0;       // mechanical turns per second, both ways
};


// The state of a QLoop at the start of a tick: the plant's (iq in A, omega in rad/s, theta in rad, the mechanical angle), the loop's (the
// voltage of the last tick per unit of the bus, the current and speed integrals per unit, the iq reference per unit, the speed reference in
// turns per speed period) and the memories of the speed sum and of the decoupling (electrical turns). It is the state a model takes from a
// run at the tick it starts, as the field weakening operating point does.
struct QState {
	double reference = 0.0;
	double iq = 0.0;
	double omega = 0.0;
	double theta = 0.0;
	double voltage = 0.0;
	double currentIntegral = 0.0;
	double speedIntegral = 0.0;
	double iqReference = 0.0;
	double speedAccumulated = 0.0;
	double speedPrevious = 0.0;
	bool speedPrimed = false;
	std::uint32_t counter = 0;
	double decouplingPrevious = 0.0;
	bool decouplingPrimed = false;
	// Whether the loop has the decoupling (the q feed-forward of the back EMF and the d cross term). Without it the q voltage has no turns
	// term, and the d voltage misses the cross term (bounded as a disturbance of the d axis, see ComputeSizes).
	bool decoupled = true;
};


// One tick of the library's loops in double, the speed loop over the current loop and the optional position loop. Step runs one tick from the
// state at its start to the state at its end. The order is the library's: the angle; the position (when given) at its period's end, which sets the
// speed reference; the speed sum (SpeedMeasure::Measure) and the speed PI at the speed period's end; the current PI with the decoupling
// (CurrentLoop); then the hold of the plant over the tick.
class QLoop {
private:
	double reference = 0.0;
	Hold hold;
	QPosition position;
	std::uint32_t positionCounter = 0;
	double iq = 0.0;
	double omega = 0.0;
	double theta = 0.0;
	double voltage = 0.0;
	double currentIntegral = 0.0;
	double speedIntegral = 0.0;
	double iqReference = 0.0;
	double speedAccumulated = 0.0;
	double speedPrevious = 0.0;
	bool speedPrimed = false;
	std::uint32_t counter = 0;
	double decouplingPrevious = 0.0;
	bool decouplingPrimed = false;
	bool decoupled = true;


public:
	QLoop(double inertia, double speedReferenceTurns, const QPosition& positionLoop = QPosition{})
		: reference(positionLoop.enabled ? 0.0 : speedReferenceTurns), hold(MakeHold(inertia)), position(positionLoop) {
	}


	// The model from a state (see QState): the position loop is not in it.
	QLoop(double inertia, const QState& state) : reference(state.reference), hold(MakeHold(inertia)) {
		iq = state.iq;
		omega = state.omega;
		theta = state.theta;
		voltage = state.voltage;
		currentIntegral = state.currentIntegral;
		speedIntegral = state.speedIntegral;
		iqReference = state.iqReference;
		speedAccumulated = state.speedAccumulated;
		speedPrevious = state.speedPrevious;
		speedPrimed = state.speedPrimed;
		counter = state.counter;
		decouplingPrevious = state.decouplingPrevious;
		decouplingPrimed = state.decouplingPrimed;
		decoupled = state.decoupled;
	}


	// The outputs at the start of the tick.
	Outputs Snapshot() const {
		Outputs outputs{};
		outputs[outputCurrent] = iq;
		outputs[outputSpeed] = omega;
		outputs[outputAngle] = theta;
		outputs[outputVoltage] = voltage;
		outputs[outputCurrentIntegral] = currentIntegral;
		return outputs;
	}


	// The q voltage of the last tick, per unit of the bus.
	double Voltage() const {
		return voltage;
	}


	// Every value the model holds at the start of a tick, so a model can start from the state of a run (QLoop(inertia, state)).
	QState State() const {
		QState state;
		state.reference = reference;
		state.iq = iq;
		state.omega = omega;
		state.theta = theta;
		state.voltage = voltage;
		state.currentIntegral = currentIntegral;
		state.speedIntegral = speedIntegral;
		state.iqReference = iqReference;
		state.speedAccumulated = speedAccumulated;
		state.speedPrevious = speedPrevious;
		state.speedPrimed = speedPrimed;
		state.counter = counter;
		state.decouplingPrevious = decouplingPrevious;
		state.decouplingPrimed = decouplingPrimed;
		state.decoupled = decoupled;
		return state;
	}


	// The speed reference of the speed loop, electrical turns per speed period.
	double SpeedReference() const {
		return reference;
	}


	void Step(double torque, const Disturbance& disturbance) {
		const double measuredCurrent = iq / currentBase + disturbance[channelCurrent];
		const double measuredAngle = theta + disturbance[channelAngle];
		const double electrical = ElectricalTurns(measuredAngle);

		// The position loop (PositionOf::Step): the fraction of the mechanical angle, the cyclic error and the proportional output.
		if (position.enabled) {
			positionCounter++;
			if (positionCounter == position.ratio) {
				positionCounter = 0;
				const double mechanical = measuredAngle / (2.0 * pi);
				const double fraction = mechanical - std::floor(mechanical);
				double error = position.reference - fraction;
				if (error > 0.5) {
					error -= 1.0;
				}
				if (error < -0.5) {
					error += 1.0;
				}
				error += disturbance[channelPositionError];
				const double output = std::clamp(position.gain * error, -position.limit, position.limit);
				reference = output * static_cast<double>(polePairs) * speedPeriod + disturbance[channelSpeedReference];
			}
		}

		// SpeedMeasure::Measure: the first tick primes the previous angle; each later tick adds its change until the period has ended.
		if (!speedPrimed) {
			speedPrevious = electrical;
			speedPrimed = true;
		} else {
			speedAccumulated += electrical - speedPrevious;
			speedPrevious = electrical;
			counter++;
			if (counter == speedRatio) {
				counter = 0;
				const double measuredSpeed = speedAccumulated + disturbance[channelSpeedSum];
				speedAccumulated = 0.0;
				const double error = reference - measuredSpeed;
				speedIntegral += SpeedIntegralStep() * error + disturbance[channelSpeedIntegral];
				iqReference = SpeedProportionalGain() * error + speedIntegral + disturbance[channelSpeedOutput];
			}
		}

		// CurrentLoop: the positional PI on the q current, then the decoupling from the angle change of the tick (none on the first tick).
		const double error = (iqReference + disturbance[channelReference]) - measuredCurrent;
		currentIntegral += CurrentIntegralStep() * error + disturbance[channelCurrentIntegral];
		double vq = CurrentProportionalGain() * error + currentIntegral;
		const double turns = decoupled && decouplingPrimed ? electrical - decouplingPrevious : 0.0;
		decouplingPrevious = electrical;
		decouplingPrimed = true;
		vq += turns * DecouplingPsi();
		vq += disturbance[channelVoltage];
		voltage = vq;

		// The hold of the plant over the tick, then the terms injected at its end.
		const double volts = busVolts * vq;
		const double nextCurrent = hold.phi[0][0] * iq + hold.phi[0][1] * omega + hold.phi[0][2] * theta + hold.voltage[0] * volts
			+ hold.torque[0] * torque;
		const double nextSpeed = hold.phi[1][0] * iq + hold.phi[1][1] * omega + hold.phi[1][2] * theta + hold.voltage[1] * volts
			+ hold.torque[1] * torque;
		const double nextAngle = hold.phi[2][0] * iq + hold.phi[2][1] * omega + hold.phi[2][2] * theta + hold.voltage[2] * volts
			+ hold.torque[2] * torque;
		iq = nextCurrent + disturbance[channelPlantCurrent];
		omega = nextSpeed + disturbance[channelPlantSpeed];
		theta = nextAngle + disturbance[channelPlantAngle];
	}
};


// The d axis: the d current PI of the library (reference zero) and the d current, one tick at a time. The axis is linear and runs at the loop's
// tick, so its responses are one set of numbers for every scenario. The hold is exact: id(next) = a id + b vd, with a = exp(-R Ts / L) and
// b = (1 - a) / R, vd in volts. The voltage it applies is the PI's output; the decoupling term of the loop (the angle change times the q
// current) is left out, because it cancels the back-EMF term of the d equation up to the cross term, which is the forcing channel.
struct DAxis {
	double current = 0.0;   // A
	double integral = 0.0;  // per unit
	double voltage = 0.0;   // per unit, the PI's output of the last tick

	void Step(const std::array<double, dChannelCount>& disturbance) {
		const double measured = current / currentBase + disturbance[dChannelCurrent];
		const double error = -measured;
		integral += CurrentIntegralStep() * error + disturbance[dChannelIntegral];
		voltage = CurrentProportionalGain() * error + integral + disturbance[dChannelVoltage];
		const double decay = std::exp(-resistance * tickTime / inductance);
		const double gain = (1.0 - decay) / resistance;
		current = decay * current + gain * busVolts * voltage + disturbance[dChannelForce];
	}
};


// The l1 gains of the d axis: for each output and channel, the sum over all lags of the absolute impulse response. The axis is linear and time
// invariant, so the sum over every earlier tick is this one number. The lags are summed to 6000 ticks; the response has decayed by then.
using DGains = std::array<std::array<double, dChannelCount>, dOutputCount>;


inline DGains BuildDGains() {
	DGains gains{};
	const std::size_t lags = 6000;
	for (std::size_t channel = 0; channel < dChannelCount; channel++) {
		DAxis axis;
		std::array<double, dChannelCount> impulse{};
		impulse[channel] = 1.0;
		const std::array<double, dChannelCount> none{};
		std::array<double, dOutputCount> sums{};
		for (std::size_t tick = 0; tick < lags; tick++) {
			axis.Step(tick == 0 ? impulse : none);
			sums[dOutputCurrent] += std::fabs(axis.current);
			sums[dOutputVoltage] += std::fabs(axis.voltage);
			sums[dOutputIntegral] += std::fabs(axis.integral);
		}
		for (std::size_t output = 0; output < dOutputCount; output++) {
			gains[output][channel] = sums[output];
		}
	}
	return gains;
}


// The propagation table of one q loop. For an output o and a channel c, the row sum at tick k is the sum over every earlier tick j < k of
// |the response of o at tick k to a unit term of c at tick j|. speedRow[c] and angleRow[c] are those sums for the speed and the angle, and
// gain[o][c] is the largest row sum of the output o over the run.
//
// The loop is linear (no limit acts in a linear scenario, which each scenario checks), and its matrices repeat with the period of the loops,
// which is the speed period (speedRatio ticks), or the position period when a position loop is given (its ratio is a multiple of the speed
// period in the scenarios, and the period is then their common multiple). The responses to terms at ticks from the period on depend only on
// the tick modulo the period. The runs of the ticks before the period are made one by one; the runs of each phase of the period are made from
// the nominal state at the phase's first term, and their lagged responses are summed with a ring of one period, which keeps the table at the
// size of one run.
struct ErrorTable {
	std::array<std::array<double, channelCount>, outputCount> gain{};
	std::array<std::vector<double>, channelCount> speedRow{};
	std::array<std::vector<double>, channelCount> angleRow{};
};


inline ErrorTable BuildErrorTableFrom(const QLoop& start, std::size_t ticks, std::size_t period = speedRatio) {
	const std::size_t starts = 2 * period;
	const Disturbance none{};

	// The nominal run, and the states before the first two periods: a term at tick j starts from the nominal state before tick j.
	std::vector<Outputs> nominal(ticks);
	std::vector<QLoop> early;
	early.reserve(starts);
	QLoop run = start;
	for (std::size_t tick = 0; tick < ticks; tick++) {
		nominal[tick] = run.Snapshot();
		if (tick < starts) {
			early.push_back(run);
		}
		run.Step(0.0, none);
	}

	ErrorTable table;
	for (std::size_t channel = 0; channel < channelCount; channel++) {
		std::array<std::vector<double>, outputCount> sums{};
		for (std::size_t output = 0; output < outputCount; output++) {
			sums[output].assign(ticks, 0.0);
		}
		Disturbance impulse{};
		impulse[channel] = 1.0;

		// The terms before the periodic regime: each one's responses are added to the rows of the ticks it reaches.
		for (std::size_t start = 0; start < period; start++) {
			QLoop copy = early[start];
			for (std::size_t tick = start; tick < ticks; tick++) {
				if (tick > start) {
					const Outputs now = copy.Snapshot();
					for (std::size_t output = 0; output < outputCount; output++) {
						sums[output][tick] += std::fabs(now[output] - nominal[tick][output]);
					}
				}
				copy.Step(0.0, tick == start ? impulse : none);
			}
		}

		// The terms of the periodic regime, one phase at a time: the phase's lagged response at lag m is the sum over m, m - period,
		// m - 2 period, ... (the terms of that phase before the tick), kept in a ring of one period.
		for (std::size_t phase = 0; phase < period; phase++) {
			const std::size_t start = period + phase;
			QLoop copy = early[start];
			std::vector<std::array<double, outputCount>> ring(period, std::array<double, outputCount>{});
			for (std::size_t tick = start; tick < ticks; tick++) {
				if (tick > start) {
					const std::size_t lag = tick - start;
					const Outputs now = copy.Snapshot();
					for (std::size_t output = 0; output < outputCount; output++) {
						const double cumulative = std::fabs(now[output] - nominal[tick][output]) + ring[lag % period][output];
						ring[lag % period][output] = cumulative;
						sums[output][tick] += cumulative;
					}
				}
				copy.Step(0.0, tick == start ? impulse : none);
			}
		}

		for (std::size_t output = 0; output < outputCount; output++) {
			table.gain[output][channel] = *std::max_element(sums[output].begin(), sums[output].end());
		}
		table.speedRow[channel] = sums[outputSpeed];
		table.angleRow[channel] = sums[outputAngle];
	}
	return table;
}


// The table of a run from zero (the state of the loop is the zero state, as TestClosedLoadStep runs it).
inline ErrorTable BuildErrorTable(double inertia, double speedReferenceTurns, std::size_t ticks, std::size_t period = speedRatio,
	const QPosition& positionLoop = QPosition{}) {
	return BuildErrorTableFrom(QLoop(inertia, speedReferenceTurns, positionLoop), ticks, period);
}


// The sizes of the terms of a run. The envelope is the largest magnitude of the model's trajectory (A, rad/s, per unit of the bus of the q
// voltage, N m of the load, electrical turns per speed period of the speed reference) and the largest derivatives of its own equations; the
// bounds are the errors of the run against the model. The magnitudes of the run are at most the envelope plus the bounds (the induction of
// the scenario headers).
struct Envelope {
	double current = 0.0;           // A
	double speed = 0.0;             // rad/s
	double voltage = 0.0;           // per unit of the bus
	double torque = 0.0;            // N m
	double speedReference = 0.0;    // electrical turns per speed period
	double currentDerivative = 0.0; // A/s, the largest |d iq / dt| of the model's own equation over the run
	double speedDerivative = 0.0;   // rad/s^2, the largest |d omega / dt| of the model's own equation over the run
};


// The bounds of the errors of a run against the model: the q current (A), the speed (rad/s), the q voltage (per unit of the bus), and the
// d current (A) and the d voltage (per unit of the bus), which are the errors of the d axis.
struct Bounds {
	double current = 0.0;
	double speed = 0.0;
	double voltage = 0.0;
	double dCurrent = 0.0;
	double dVoltage = 0.0;
};


// The arithmetic of a run. A float or double rounds each operation to its unit roundoff, relative to its value; an IQ<24, 64> rounds each
// operation to half an LSB of Q24, absolute. The angle of a tick is rounded by the mechanical turns and their product with the pole pairs, and
// the speed reference by its conversion to turns per period.
struct Arithmetic {
	bool relative = true;
	double roundoff = 0.0;       // relative: the unit roundoff; absolute: half an LSB
	double angleTurns = 0.0;     // electrical turns of one measured angle
	double referenceTurns = 0.0; // turns per period of the speed reference, the rounding of its conversion
	// A sensorless angle (sensed false): the loop's angle is the observer's, with the error angleTurns at the Park transform (first order,
	// and the second order below). The encoder's measured angle (channelAngle) is then not in the model, and the speed sum's error over a
	// period is speedSumTurns (the difference of the period's end angles, at most twice the error bound).
	bool sensed = true;
	double speedSumTurns = 0.0;
	// Without the decoupling (decoupled false): the q voltage has no turns term, and the d voltage misses the cross term -w Lq iq, a
	// disturbance of the d axis bounded by w Lq iq over the bus (ComputeSizes).
	bool decoupled = true;
};


// The sizes of the terms of one tick: one per channel of the q model, and one per channel of the d axis.
struct Sizes {
	std::array<double, channelCount> channel{};
	std::array<double, dChannelCount> dChannel{};
};


inline double OperationError(const Arithmetic& arithmetic, double operations, double magnitude) {
	if (arithmetic.relative) {
		return operations * arithmetic.roundoff * magnitude;
	}
	return operations * arithmetic.roundoff;
}


// The sizes of the terms of a tick, for the envelope and the bounds of the errors so far.
//
// The q current equation of the run is its model equation plus the error of its terms: the applied voltage (the model's voltage plus the
// voltage bound), the resistive drop and the back-EMF term of the q current, and the d current cross term p L id omega. The speed equation's
// error is the error of the q current times 1.5 p psi / J. The d equation of the run is its PI voltage less its resistive drop, plus the cross
// term epsilon = p omega iq - p omega_k iq_k, which the decoupling leaves over; epsilon moves the d current over the tick by Ts times its size.
// The variation of epsilon and of the q equation's products over a tick is bounded by the tick times the derivatives of the factors.
// The Runge-Kutta integrator of the plant (four substeps of h = Ts / 4) is bounded for its linear part. Its one-step error is at most
// (h lambda)^5 / 120 times e^(h lambda) times the state (the classical local error of the four-stage method, for the linear part, whose
// Taylor polynomial of degree four is the step map), and the errors of the earlier substeps are carried by e^(h lambda) each. With lambda the
// infinity norm of the full Jacobian of the plant over the box of the run (the bilinear entries p omega on the d and q rows included, at the
// largest speed of the run plus its bound, and the currents at their bounds), the tick's error is at most (Ts lambda)^5 e^(Ts lambda) /
// (120 4^4) times the state. The state norm is the largest of iq, omega and id in their units. The linear-part form is taken over the whole
// box: the speed term is a state-dependent entry of the matrix, and the norm takes its largest value on the box. The bilinear rate (omega id
// in the q equation, omega iq in the d equation) is not linear, so the RK4 quadrature of its product is a term of its own: 4 (h^5 / 2880)
// lambda^4 e^(lambda Ts) times the product, for h = Ts / 4, as ClosedLoopOperatingPoint.h has it (rkNonlinear). It enters the q current
// channel with omega id and the d current channel with omega iq, at their box values. The two models use the same form.
//
// The IQ sizes are derived from their parts, with u = 2^-25 (half an LSB of Q24, each multiply, add or narrow rounds once to it) and
// t = 2^-24 (at most one LSB of the sine table, for each sine and cosine of the Park and inverse Park transforms, Trig table of IQTrig.h).
// The current (per unit of CurrentBase), from the two phase currents (each rounded once by the harness, u), the Clarke beta (u), and the Park
// products and their sum (3 u), with the sine table at t times |alpha| + |beta| <= 2 ||i||: iq = (cos/sqrt3 - sin) a + (2 cos / sqrt3) b
// gives sensitivities 1 + 1/sqrt3 and 2/sqrt3 to the two phases, so the phases give 2 u (1 + sqrt3) = 5.46 u. The size is
// (5.46 + 1 + 3) u + 2 t ||i|| = (9.46 + 4 ||i||) u. The measured angle's error (2 pi angleTurns electrical rad, the rounding of the angle) rotates the
// measured pair, so the measured q current reads id times it more: |id| / CB times 2 pi angleTurns, with |id| at its bound. For a float, |id| at
// its bound of 1.02e-2 A gives 1.02e-2 A times 2 pi 2^-21 = 3.1e-8 A. The d current reads -iq times it more, in the d channel. The voltage (per unit of
// the bus): the PI's proportional product (u), its integral step
// product (u), the integrator narrowed (u), and the output sum (u): 4 u; the decoupling's three operands, at 1.25 LSB of Q24 (2.5 u, the
// library's own sum); the inverse Park's two products and sum for alpha (3 u) and for beta (3 u), the sine table at t (|vd| + |vq|) <=
// t sqrt2 / 2 = 1.41 u for each, the beta duty product (sqrt3/2 beta, u); the harness takes |dvq| <= |dalpha| + |dbeta|. The size is
// 4 u + 2.5 u + (3 + 1.41) u + (3 + 1.41 + 1) u = 16.33 u.
inline Sizes ComputeSizes(const Envelope& envelope, const Bounds& bounds, const Arithmetic& arithmetic, double inertia) {
	const double p = static_cast<double>(polePairs);
	const double ts = tickTime;
	const double iqSup = envelope.current + bounds.current;
	const double omegaSup = envelope.speed + bounds.speed;
	const double idSup = bounds.dCurrent;

	const double currentDerivative = envelope.currentDerivative + (busVolts * bounds.voltage + resistance * bounds.current
		+ p * flux * bounds.speed + p * inductance * idSup * omegaSup) / inductance;
	const double speedDerivative = envelope.speedDerivative + 1.5 * p * flux * bounds.current / inertia;
	const double epsilon = p * (ts * speedDerivative * iqSup + omegaSup * ts * currentDerivative);
	const double currentDerivativeD = (busVolts * bounds.dVoltage + resistance * idSup) / inductance + epsilon;
	const double crossQ = p * (ts * speedDerivative * idSup + omegaSup * ts * currentDerivativeD);

	// The infinity norm (largest absolute row sum) of the Jacobian of the plant in (id, iq, omega, theta), with Ld = Lq = L, over the box of the
	// run: |id| <= idSup, |iq| <= iqSup and |omega| <= omegaSup. The rows: d id/dt has -R/L on id, p omega on iq and p iq on omega; d iq/dt has
	// -p omega on id, -R/L on iq and -p (L id + psi)/L on omega; d omega/dt has 1.5 p psi / J on iq; d theta/dt is omega. Each entry is taken at
	// the largest magnitude it has on the box, so the norm covers the speed terms of the d and q rows at the speed of the run plus its bound.
	const double rowD = resistance / inductance + p * (omegaSup + iqSup);
	const double rowQ = resistance / inductance + p * omegaSup + p * (idSup + flux / inductance);
	const double lambda = std::max({ rowD, rowQ, 1.5 * p * flux / inertia, 1.0 });
	const double stateNorm = std::max({ iqSup, omegaSup, idSup });
	const double integratorError = std::pow(ts * lambda, 5.0) * std::exp(ts * lambda) / (120.0 * 256.0) * stateNorm;

	// The quadrature of the bilinear rate, in the form of ClosedLoopOperatingPoint.h (BuildOpTable's plant, rkNonlinear): with h = Ts / 4, the
	// RK4 quadrature of a product of the electrical speed with a current is 4 (h^5 / 2880) lambda^4 e^(lambda Ts) times that product. The d end
	// takes the product of the speed with iq, and the q end the product of the speed with id; both are at their box values.
	const double h = ts / 4.0;
	const double quadrature = 4.0 * std::pow(h, 5.0) / 2880.0 * std::pow(lambda, 4.0) * std::exp(ts * lambda);
	const double electricalSpeed = p * omegaSup;
	const double bilinearD = quadrature * electricalSpeed * iqSup;
	const double bilinearQ = quadrature * electricalSpeed * idSup;

	// The speed sum is exact on the grid of an IQ (its angles are multiples of the LSB, and so are their differences); a float rounds each of
	// its forty additions, and the sum is of at most the speed's bound plus the envelope, in turns per period.
	const double speedSumTurns = (envelope.speed + bounds.speed) * speedPeriod * p / (2.0 * pi);
	const double sumRounding = arithmetic.relative ? OperationError(arithmetic, 40.0, speedSumTurns) : 0.0;

	// The measured angle is off by its rounding in electrical turns, which rotates the measured dq pair: the measured q current reads id times
	// the angle error more, and the measured d current reads -iq times it more (per unit of CurrentBase).
	const double angleRadians = 2.0 * pi * arithmetic.angleTurns;
	const double angleCurrent = idSup / currentBase * angleRadians;
	const double angleCurrentD = iqSup / currentBase * angleRadians;
	// The second-order part of the rotation: the measured d current differs by id (cos e - 1) and the measured q current by iq (cos e - 1),
	// each bounded by the current times e^2 / 2 (the encoder's rounding model has no such term: its error is first order only).
	const double angleSecond = arithmetic.sensed ? 0.0 : iqSup / currentBase * angleRadians * angleRadians / 2.0;
	const double angleSecondD = arithmetic.sensed ? 0.0 : idSup / currentBase * angleRadians * angleRadians / 2.0;

	Sizes sizes;
	const double statorCurrent = (iqSup + idSup) / currentBase;
	if (arithmetic.relative) {
		sizes.channel[channelCurrent] = OperationError(arithmetic, 4.0, iqSup / currentBase) + angleCurrent;
	} else {
		sizes.channel[channelCurrent] = (9.46 + 4.0 * statorCurrent) * arithmetic.roundoff + angleCurrent;
	}
	sizes.channel[channelCurrent] += angleSecond;
	sizes.channel[channelAngle] = arithmetic.sensed ? 2.0 * pi * arithmetic.angleTurns / p : 0.0;
	sizes.channel[channelSpeedSum] = sumRounding + arithmetic.referenceTurns + arithmetic.speedSumTurns;
	sizes.channel[channelSpeedIntegral] = OperationError(arithmetic, 2.0, 1.0);
	sizes.channel[channelSpeedOutput] = OperationError(arithmetic, 3.0, 1.0);
	sizes.channel[channelCurrentIntegral] = OperationError(arithmetic, 2.0, 1.0);
	sizes.channel[channelReference] = OperationError(arithmetic, 1.0, 1.0);
	if (arithmetic.relative) {
		sizes.channel[channelVoltage] = OperationError(arithmetic, 12.0, 0.5);
	} else {
		sizes.channel[channelVoltage] = 16.33 * arithmetic.roundoff;
	}
	sizes.channel[channelPlantCurrent] = ts * crossQ + integratorError + bilinearQ;
	sizes.channel[channelPlantSpeed] = integratorError;
	sizes.channel[channelPlantAngle] = ts * integratorError;
	sizes.channel[channelSpeedReference] = OperationError(arithmetic, 2.0, envelope.speedReference);
	sizes.channel[channelPositionError] = OperationError(arithmetic, 2.0, 0.5);

	sizes.dChannel[dChannelCurrent] = OperationError(arithmetic, 4.0, idSup / currentBase) + angleCurrentD + angleSecondD;
	sizes.dChannel[dChannelIntegral] = OperationError(arithmetic, 2.0, 1.0);
	sizes.dChannel[dChannelVoltage] = OperationError(arithmetic, 12.0, 0.5);
	if (!arithmetic.decoupled) {
		// The missing cross term of the d voltage: w_e Lq iq (volts, iq in amperes) over the bus, with w_e = p omega.
		sizes.dChannel[dChannelVoltage] += p * omegaSup * inductance * iqSup / busVolts;
	}
	sizes.dChannel[dChannelForce] = ts * epsilon + integratorError + bilinearD;
	return sizes;
}


// The least fixed point of the bounds: the induction takes the bounds as the sums of the propagated sizes, and the sizes as functions of the
// bounds. The map is monotone, so the iteration from zero converges to the least bound that holds for every tick.
inline Bounds SolveBounds(const ErrorTable& table, const DGains& dGains, const Envelope& envelope, const Arithmetic& arithmetic,
	double inertia) {
	Bounds bounds;
	for (std::size_t iteration = 0; iteration < 100000; iteration++) {
		const Sizes sizes = ComputeSizes(envelope, bounds, arithmetic, inertia);
		Bounds next;
		for (std::size_t channel = 0; channel < channelCount; channel++) {
			next.current += table.gain[outputCurrent][channel] * sizes.channel[channel];
			next.speed += table.gain[outputSpeed][channel] * sizes.channel[channel];
			next.voltage += table.gain[outputVoltage][channel] * sizes.channel[channel];
		}
		for (std::size_t channel = 0; channel < dChannelCount; channel++) {
			next.dCurrent += dGains[dOutputCurrent][channel] * sizes.dChannel[channel];
			next.dVoltage += dGains[dOutputVoltage][channel] * sizes.dChannel[channel];
		}
		const double change = std::max({ std::fabs(next.current - bounds.current), std::fabs(next.speed - bounds.speed),
			std::fabs(next.voltage - bounds.voltage), std::fabs(next.dCurrent - bounds.dCurrent),
			std::fabs(next.dVoltage - bounds.dVoltage) });
		bounds = next;
		if (change <= 1.0e-18) {
			break;
		}
	}
	return bounds;
}


// The bound of the speed at tick k: the sum over the channels of the size of each term times its speed row sum at k.
inline double SpeedBound(const ErrorTable& table, const Sizes& sizes, std::size_t tick) {
	double bound = 0.0;
	for (std::size_t channel = 0; channel < channelCount; channel++) {
		bound += sizes.channel[channel] * table.speedRow[channel][tick];
	}
	return bound;
}


// The bound of the shaft angle at tick k, rad.
inline double AngleBound(const ErrorTable& table, const Sizes& sizes, std::size_t tick) {
	double bound = 0.0;
	for (std::size_t channel = 0; channel < channelCount; channel++) {
		bound += sizes.channel[channel] * table.angleRow[channel][tick];
	}
	return bound;
}


// A run of the model: its outputs before each tick, and its envelope.
struct Trajectory {
	std::vector<Outputs> outputs;
	Envelope envelope;
};


// The model's run of the given ticks, with the load torque of each tick (an empty schedule is no load) and the optional position loop. The
// envelope's derivatives are those of the model's own equations at the outputs of each tick, with the voltage applied in the tick.
inline Trajectory RunTrajectoryFrom(const QLoop& start, double inertia, std::size_t ticks, const std::vector<double>& torque) {
	Trajectory trajectory;
	trajectory.outputs.reserve(ticks);
	QLoop loop = start;
	const Disturbance none{};
	for (std::size_t tick = 0; tick < ticks; tick++) {
		const double load = torque.empty() ? 0.0 : torque[tick];
		const Outputs outputs = loop.Snapshot();
		trajectory.outputs.push_back(outputs);
		Envelope& envelope = trajectory.envelope;
		envelope.current = std::max(envelope.current, std::fabs(outputs[outputCurrent]));
		envelope.speed = std::max(envelope.speed, std::fabs(outputs[outputSpeed]));
		envelope.voltage = std::max(envelope.voltage, std::fabs(outputs[outputVoltage]));
		envelope.torque = std::max(envelope.torque, std::fabs(load));
		envelope.speedReference = std::max(envelope.speedReference, std::fabs(loop.SpeedReference()));
		loop.Step(load, none);
	}

	const double p = static_cast<double>(polePairs);
	for (std::size_t tick = 0; tick + 1 < ticks; tick++) {
		const Outputs& now = trajectory.outputs[tick];
		const double load = torque.empty() ? 0.0 : torque[tick];
		const double applied = busVolts * trajectory.outputs[tick + 1][outputVoltage];
		const double currentRate = (applied - resistance * now[outputCurrent] - p * flux * now[outputSpeed]) / inductance;
		const double speedRate = (1.5 * p * flux * now[outputCurrent] - load) / inertia;
		trajectory.envelope.currentDerivative = std::max(trajectory.envelope.currentDerivative, std::fabs(currentRate));
		trajectory.envelope.speedDerivative = std::max(trajectory.envelope.speedDerivative, std::fabs(speedRate));
	}
	return trajectory;
}


// The model's run from zero state (see RunTrajectoryFrom for the run from a state).
inline Trajectory RunTrajectory(double inertia, double referenceTurns, std::size_t ticks, const std::vector<double>& torque,
	const QPosition& positionLoop = QPosition{}) {
	return RunTrajectoryFrom(QLoop(inertia, referenceTurns, positionLoop), inertia, ticks, torque);
}


// The first sample at which the trace reaches the level, with the bound of each sample added (sign +1) or taken away (sign -1).
inline std::size_t FirstAtLeast(const std::vector<double>& trace, const std::vector<double>& bound, double level, double sign) {
	for (std::size_t sample = 0; sample < trace.size(); sample++) {
		if (trace[sample] + sign * bound[sample] >= level) {
			return sample;
		}
	}
	return trace.size();
}


// The last sample whose distance from the reference is outside the band, with the bound of each sample added to the distance (sign +1) or
// taken away from it (sign -1).
inline std::size_t LastOutside(const std::vector<double>& trace, const std::vector<double>& bound, double reference, double band, double sign) {
	std::size_t last = 0;
	for (std::size_t sample = 0; sample < trace.size(); sample++) {
		if (std::fabs(trace[sample] - reference) + sign * bound[sample] > band) {
			last = sample;
		}
	}
	return last;
}


// Checks a run of the speed against the model. The run has one sample per speed period (the speed at the start of the period, every
// periodTicks ticks, sampleTime seconds apart), and the reference is in rad/s. Each sample is within its bound of the model; the overshoot is
// within the largest bound; the 10 and 90 percent crossings lie between the model's crossings moved by the bound; the last sample outside the
// 2 percent band lies between the model's last samples outside it, moved by the bound, and the run settles before the end. The bounds and the
// largest error are printed, with the largest size of each channel at the end of the run.
inline void CheckSpeedAgainstModel(const char* name, const std::vector<double>& speeds, const Trajectory& model, const ErrorTable& table,
	const DGains& dGains, const Arithmetic& arithmetic, double inertia, double reference, std::size_t periodTicks, double sampleTime) {
	const Bounds bounds = SolveBounds(table, dGains, model.envelope, arithmetic, inertia);
	const Sizes sizes = ComputeSizes(model.envelope, bounds, arithmetic, inertia);
	const std::size_t count = speeds.size();
	std::printf("%s bounds: current %.4e A, speed %.4e rad/s, voltage %.4e per unit, d current %.4e A, d voltage %.4e per unit\n", name,
		bounds.current, bounds.speed, bounds.voltage, bounds.dCurrent, bounds.dVoltage);

	std::vector<double> modelSpeeds(count);
	std::vector<double> bound(count);
	bool allInside = true;
	double largestError = 0.0;
	double largestBound = 0.0;
	std::size_t largest = 0;
	for (std::size_t sample = 0; sample < count; sample++) {
		modelSpeeds[sample] = model.outputs[sample * periodTicks][outputSpeed];
		bound[sample] = SpeedBound(table, sizes, sample * periodTicks);
		const double error = std::fabs(speeds[sample] - modelSpeeds[sample]);
		allInside = allInside && error <= bound[sample];
		if (error > largestError) {
			largestError = error;
			largest = sample;
		}
		largestBound = std::max(largestBound, bound[sample]);
	}
	char label[160];
	std::snprintf(label, sizeof(label), "%s: every sample of the speed within its bound of the model", name);
	FOCCheck::Expect(allInside, label, __LINE__);
	std::printf("%s largest error %.4e rad/s at sample %zu (t = %.4f s), bound there %.4e rad/s\n", name, largestError, largest,
		static_cast<double>(largest) * sampleTime, bound[largest]);
	for (std::size_t channel = 0; channel < channelCount; channel++) {
		std::printf("%s   channel %zu: size %.4e, speed gain %.4e, at the last sample %.4e rad/s\n", name, channel, sizes.channel[channel],
			table.gain[outputSpeed][channel], sizes.channel[channel] * table.speedRow[channel].back());
	}
	for (std::size_t channel = 0; channel < dChannelCount; channel++) {
		std::printf("%s   d channel %zu: size %.4e A, current gain %.4e\n", name, channel, sizes.dChannel[channel],
			dGains[dOutputCurrent][channel]);
	}

	const StepMetrics modelMetrics = Measure(modelSpeeds, reference, sampleTime);
	const StepMetrics runMetrics = Measure(speeds, reference, sampleTime);
	std::printf("%s model: overshoot %.5f, rise %.4f s, settling %.4f s; run: overshoot %.5f, rise %.4f s, settling %.4f s\n", name,
		modelMetrics.overshoot, modelMetrics.rise, modelMetrics.settling, runMetrics.overshoot, runMetrics.rise, runMetrics.settling);

	double modelPeak = 0.0;
	double runPeak = 0.0;
	for (std::size_t sample = 0; sample < count; sample++) {
		modelPeak = std::max(modelPeak, modelSpeeds[sample]);
		runPeak = std::max(runPeak, speeds[sample]);
	}
	std::snprintf(label, sizeof(label), "%s: the overshoot within the largest bound", name);
	FOCCheck::Report(label, std::fabs(runPeak - modelPeak), largestBound, __LINE__);

	const std::vector<double> none(count, 0.0);
	const std::size_t lowTen = FirstAtLeast(modelSpeeds, bound, 0.1 * reference, 1.0);
	const std::size_t highTen = FirstAtLeast(modelSpeeds, bound, 0.1 * reference, -1.0);
	const std::size_t lowNinety = FirstAtLeast(modelSpeeds, bound, 0.9 * reference, 1.0);
	const std::size_t highNinety = FirstAtLeast(modelSpeeds, bound, 0.9 * reference, -1.0);
	const std::size_t runTen = FirstAtLeast(speeds, none, 0.1 * reference, 1.0);
	const std::size_t runNinety = FirstAtLeast(speeds, none, 0.9 * reference, 1.0);
	const bool riseInside = runTen >= lowTen && runTen <= highTen && runNinety >= lowNinety && runNinety <= highNinety;
	std::printf("%s rise: the run's 10 and 90 percent samples are %zu and %zu; the model's bounds are [%zu, %zu] and [%zu, %zu]\n", name,
		runTen, runNinety, lowTen, highTen, lowNinety, highNinety);
	std::snprintf(label, sizeof(label), "%s: the rise within the bound of the model", name);
	FOCCheck::Expect(riseInside, label, __LINE__);

	const double band = 0.02 * reference;
	const std::size_t runLast = LastOutside(speeds, none, reference, band, 1.0);
	const std::size_t modelLastFar = LastOutside(modelSpeeds, bound, reference, band, 1.0);
	const std::size_t modelLastNear = LastOutside(modelSpeeds, bound, reference, band, -1.0);
	const bool settleInside = runLast >= modelLastNear && runLast <= modelLastFar;
	std::printf("%s settling: the run's last sample outside the band is %zu; the model's bounds are [%zu, %zu]\n", name, runLast,
		modelLastNear, modelLastFar);
	std::snprintf(label, sizeof(label), "%s: the settling within the bound of the model", name);
	FOCCheck::Expect(settleInside, label, __LINE__);
	std::snprintf(label, sizeof(label), "%s: the run settles before the end", name);
	FOCCheck::Expect(runLast + 1 < count, label, __LINE__);
}


}
