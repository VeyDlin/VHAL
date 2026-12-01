#include <Utilities/Math/Compensation/Cogging/Cogging.h>
#include <Utilities/Math/Simulation/Mechanics/Rotor.h>
#include <Utilities/Math/Simulation/Motors/TorqueSource.h>
#include <Utilities/Math/Simulation/Plant.h>
#include <VhalCheck.h>
#include <cmath>
#include <cstddef>


// The closed loop of the anti-cogging table on a rotor. The plant is the existing rotor with its torque input, and no new plant is
// added: the cogging torque is a declared test input, a harmonic of four cycles per turn, computed by the test from the rotor's angle and
// subtracted from the drive torque each tick. It is not a motor's cogging. The drive is a constant 0.2 N m with the compensation added,
// so the torque on the rotor is drive + table(theta) - cogging(theta), and each tick the table is read at the rotor's angle.
//
// The table is set point by point to the declared profile (the learning mode is tested in TestCogging), so this test checks the loop:
// the table, its interpolation and the subtraction in the plant's tick.
//
// Bounds, derived before the run. The table is linear between N = 64 points over one turn, so its error against the profile is at most
// (h^2 / 8) max |r''|, with h = 1 / 64 turn and r(theta) = A sin(2 pi 4 theta), A = 0.05 N m, |r''| <= A (8 pi)^2 = 31.6 N m per turn^2.
// That is 9.6e-4 N m, and the check allows 1e-3 N m at every tick, at every angle. The speed ripple is the linear response of the rotor to
// its torque ripple; with the table the torque ripple is at most 1e-3 N m against 0.05 N m without it, so the peak-to-peak speed ripple
// with the table is at most 1e-3 / 0.05 = 0.02 of the ripple without it. The check uses that ratio with no margin. A failing run is
// reported with its measured value, and the ratio is not widened.
namespace {


constexpr double pi = 3.14159265358979323846;
constexpr double tickSeconds = 0.001;
constexpr double driveTorque = 0.2;
constexpr double cogAmplitude = 0.05;
constexpr double cogHarmonic = 4.0;
constexpr double residualBound = 1.0e-3;
constexpr double rippleRatio = 0.02;


// J = 0.01 kg m^2 and b = 0.02 N m s/rad: the speed settles at 10 rad/s with a time constant of 0.5 s.
using Loop = Simulation::Plant<+[] {
	return Simulation::PlantBuilder<double>()
		.Add<Simulation::Rotor>()
			.Inertia(0.01)
			.Viscous(0.02)
		.Add<Simulation::TorqueSource>()
			.Command(0.0)
		.Substeps(10);
}>;


using Table = Compensation::Cogging<+[] {
	return Compensation::CoggingBuilder<double>().Points(64).Table();
}>;


// The declared cogging torque at an angle in turns, N m. A test input.
double Cogging(double turns) {
	return cogAmplitude * std::sin(2.0 * pi * cogHarmonic * turns);
}


struct RunResult {
	double residual;
	double ripple;
};


// Runs ten seconds (ten time constants) and measures the largest residual between the table and the cogging over the run, and the
// peak-to-peak speed over the last second. A null table runs without compensation.
RunResult Simulate(const Table* table) {
	Loop loop;
	RunResult result{0.0, 0.0};
	double low = 1.0e300;
	double high = -1.0e300;
	const int ticks = 10000;
	const int window = 1000;

	for (int tick = 0; tick < ticks; ++tick) {
		const double turns = loop.Get<Simulation::Rotor>().ThetaM() / (2.0 * pi);
		const double cogging = Cogging(turns);
		const double compensation = table != nullptr ? table->Torque(turns) : 0.0;

		loop.Get<Simulation::TorqueSource>().SetCommand(driveTorque + compensation - cogging);
		loop.Advance(tickSeconds);

		const double residual = std::fabs(compensation - cogging);

		if (residual > result.residual) {
			result.residual = residual;
		}

		if (tick >= ticks - window) {
			const double speed = loop.Get<Simulation::Rotor>().Speed();

			if (speed < low) {
				low = speed;
			}

			if (speed > high) {
				high = speed;
			}
		}
	}

	result.ripple = high - low;

	return result;
}


}


int main() {
	Table table;

	for (std::size_t index = 0; index < 64; ++index) {
		const double turns = static_cast<double>(index) / 64.0;

		VHAL_CHECK(table.SetPoint(index, Cogging(turns)) == ResultStatus::ok);
	}

	const RunResult without = Simulate(nullptr);
	const RunResult with = Simulate(&table);

	// Without the table the cogging moves the speed, so the comparison is of a real ripple.
	VHAL_CHECK(without.ripple > 1.0e-3);

	// The table tracks the declared cogging at every tick, to the bound of its interpolation.
	VHAL_CHECK(with.residual <= residualBound);

	// The table lowers the speed ripple to a tenth of its value without the table, or less.
	VHAL_CHECK(with.ripple <= rippleRatio * without.ripple);

	return VhalCheck::Finish("TestCoggingLoop");
}
