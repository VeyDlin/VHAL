#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/PID/Controller.h>
#include <Utilities/Math/Simulation/Integrator.h>
#include <Utilities/Math/Simulation/Mechanics/Loads.h>
#include <Utilities/Math/Simulation/Mechanics/Rotor.h>
#include <Utilities/Math/Simulation/Motors/BrushedDc.h>
#include <Utilities/Math/Simulation/Motors/MaxonEc45Flat251601.h>
#include <Utilities/Math/Simulation/Plant.h>
#include <VhalCheck.h>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <vector>


// Closed-loop host test of the speed PI in iq24: the controller of the closed-loop test (the same gains, the same 40 rad/s step, the same
// rate of 20 kHz) runs in iq24 and drives the double plant, and its speed is compared with the double controller's.
//
// Bound, derived before the run: the inputs are rounded to iq24 (2^-24, about 6e-8) after the float conversion (the speed of 40 rad/s
// has a float resolution of about 2.4e-6). The output error is then the input error times Kp plus the rounding of the integrator per
// step (half an LSB of iq24 per product, 3e-8 V, over 400 steps). The speed error is the output error through the plant's DC gain
// 1 / Kt (about 30 rad/s per V). The bound on the speed is 1e-3 rad/s, far above the sum of those errors (about 1e-4 rad/s).


namespace {


constexpr double kPeriod = 1.0 / 20000.0;
constexpr double kResistance = Simulation::MaxonEc45Flat251601::TerminalResistance;
constexpr double kInductance = Simulation::MaxonEc45Flat251601::TerminalInductance;
constexpr double kTorqueConstant = Simulation::MaxonEc45Flat251601::TorqueConstant;
constexpr double kRotorInertia = Simulation::MaxonEc45Flat251601::RotorInertia;


constexpr Simulation::BrushedDc<double>::Parameters kMotor{ kResistance, kInductance, kTorqueConstant };


using Drive = Simulation::Plant<+[] {
	return Simulation::PlantBuilder<double>()
		.Add<Simulation::BrushedDc>(kMotor)
		.Add<Simulation::Rotor>()
		.Inertia(kRotorInertia)
		.Add<Simulation::ConstantLoad>()
		.Substeps(4);
}>;

using FloatPi = PID::Controller<+[] {
	return PID::Builder<double>().Proportional(1.0).Integral(1.0).OutputLimits(-24.0, 24.0).FixedRate(20000);
}>;

using IqPi = PID::Controller<+[] {
	return PID::Builder<iq24>().Proportional(1.0f).Integral(1.0f).OutputLimits(-24.0f, 24.0f).FixedRate(20000);
}>;


// The run of the speed loop: the controller's output drives the plant, and the speed of each sample is recorded. The controller is a
// template argument, so the iq24 and double versions take the same path.
template<typename Speed, typename Convert>
std::vector<double> RunStep(Speed& controller, double reference, std::size_t count, Convert convert, double& firstCommand) {
	Drive drive;
	std::vector<double> speeds;
	speeds.reserve(count);

	for (std::size_t index = 0; index < count; ++index) {
		const double measured = drive.template Get<Simulation::Rotor>().Speed();
		speeds.push_back(measured);

		convert(controller, reference, measured);
		const double command = convert.command(controller);
		if (index == 0) {
			firstCommand = command;
		}
		drive.template Get<Simulation::BrushedDc>().SetVoltageCommand(command);
		drive.Advance(kPeriod);
	}
	return speeds;
}


struct DoubleConvert {
	void operator()(FloatPi& controller, double reference, double measured) const {
		controller.SetReference(reference).SetFeedback(measured).Resolve();
	}


	double command(const FloatPi& controller) const {
		return controller.Get();
	}
};


struct IqConvert {
	void operator()(IqPi& controller, double reference, double measured) const {
		controller.SetReference(iq24::FromFloat(static_cast<float>(reference)))
			.SetFeedback(iq24::FromFloat(static_cast<float>(measured)))
			.Resolve();
	}


	double command(const IqPi& controller) const {
		return static_cast<double>(controller.Get().ToFloat());
	}
};


}


int main() {
	const double proportional = 0.346312;
	const double integral = 29.32972;
	const double step = 40.0;
	const std::size_t count = 400;

	FloatPi floatPi;
	VHAL_CHECK(floatPi.SetProportional(proportional) == ResultStatus::ok);
	VHAL_CHECK(floatPi.SetIntegral(integral) == ResultStatus::ok);
	IqPi iqPi;
	VHAL_CHECK(iqPi.SetProportional(iq24::FromFloat(static_cast<float>(proportional))) == ResultStatus::ok);
	VHAL_CHECK(iqPi.SetIntegral(iq24::FromFloat(static_cast<float>(integral))) == ResultStatus::ok);

	double floatFirst = 0.0;
	double iqFirst = 0.0;
	const std::vector<double> floatSpeeds = RunStep(floatPi, step, count, DoubleConvert{}, floatFirst);
	const std::vector<double> iqSpeeds = RunStep(iqPi, step, count, IqConvert{}, iqFirst);

	double largest = 0.0;
	for (std::size_t index = 0; index < count; ++index) {
		largest = std::max(largest, std::fabs(floatSpeeds[index] - iqSpeeds[index]));
	}
	const double bound = 1e-3;

	std::printf("first command: double %.6f V, iq24 %.6f V\n", floatFirst, iqFirst);
	std::printf("speed at 20 ms: double %.6f rad/s, iq24 %.6f rad/s\n", floatSpeeds.back(), iqSpeeds.back());
	std::printf("largest speed difference %.6f rad/s (bound %.6f)\n", largest, bound);

	VHAL_CHECK(std::fabs(iqFirst - floatFirst) <= 1e-3);
	VHAL_CHECK(largest <= bound);
	return VhalCheck::Finish("PidClosedLoopIq");
}
