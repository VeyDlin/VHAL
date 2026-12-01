#include <Utilities/Math/Robotics/Control/Impedance.h>
#include <Utilities/Math/Simulation/Integrator.h>
#include <Utilities/Math/Simulation/Mechanics/MassSpringDamper.h>
#include <VhalCheck.h>
#include <array>
#include <cmath>
#include <numbers>


// Host tests of the one-axis impedance and admittance blocks. The impedance law is Lynch and Park (2017), eq. 11.64 (the target
// behaviour M x'' + B x' + K x = f_ext) and eq. 11.65 (the control law with the arm model): with the references x_d, the force the
// actuator applies to a mass m is u = M_d x_d'' - B_d (x' - x_d') - K_d (x - x_d) (no shaping), and with the inertia shaping
// u = (m - M_d) x'' + M_d x_d'' - B_d (x' - x_d') - K_d (x - x_d). The admittance is the exact zero-order-hold update of the second-order
// system M x'' + B x' + K x = f_ext (derived in the wiki; the steps are on its page).
//
// Expected values. The owner's configuration: M_d = 2, B_d = 40, K_d = 400. Its natural frequency is sqrt(K/M) = 14.142, its damping
// ratio is B / (2 sqrt(K M)) = 0.7071, its damped frequency is 10 and its decay rate is sigma = B / (2M) = 10.
//
// Closed-loop bound (derived before the run). The plant is m x'' = u + f_ext with m = M_d, f_ext = 10 N, and the references zero. The
// target is then exact, and the response is x(t) = 0.025 (1 - e^(-10 t) (cos 10 t + sin 10 t)). The integrator is classic RK4 with
// h = 1e-3 s over t = 1 s. Its global error is at most (h^4 / 120) T max|x^(5)|, with max|x^(5)| <= 2 * 0.025 * omega_n^5 = 2.8e4 for
// omega_n = 14.142: 2.4e-16 * 2.8e4 = 7e-12. The test bound is 1e-7 m, far above that.
//
// Admittance bound (derived before the run). The update is exact for a force held over each sample, so the only error is the rounding of
// the coefficients (the constexpr exponential has a relative error of about 1e-14) and of the state. Each coefficient error is at most
// 1e-14 in magnitude; the response F/K is at most 0.025 in these tests, so the error per sample is at most 1e-14 * 0.025 / K-scale and
// over 1000 samples the sum stays below 1e-11. The test bound is 1e-9.


namespace {


using Compliance = Robotics::Impedance<+[] {
	return Robotics::ImpedanceBuilder<double>()
		.Impedance()
		.Axis()
		.Mass(2.0)
		.Damping(40.0)
		.Stiffness(400.0);
}>;


using ComplianceSaturated = Robotics::Impedance<+[] {
	return Robotics::ImpedanceBuilder<double>()
		.Impedance()
		.Axis()
		.Mass(2.0)
		.Damping(40.0)
		.Stiffness(400.0)
		.Saturation(30.0);
}>;


using ComplianceShaped = Robotics::Impedance<+[] {
	return Robotics::ImpedanceBuilder<double>()
		.Impedance()
		.Axis()
		.Mass(2.0)
		.Damping(40.0)
		.Stiffness(400.0)
		.InertiaShaping(3.0);
}>;


using Admittance = Robotics::Impedance<+[] {
	return Robotics::ImpedanceBuilder<double>()
		.Admittance()
		.Axis()
		.Mass(2.0)
		.Damping(40.0)
		.Stiffness(400.0)
		.Period(0.001);
}>;


using AdmittanceOverdamped = Robotics::Impedance<+[] {
	return Robotics::ImpedanceBuilder<double>()
		.Admittance()
		.Axis()
		.Mass(1.0)
		.Damping(6.0)
		.Stiffness(5.0)
		.Period(0.001);
}>;


using AdmittanceCritical = Robotics::Impedance<+[] {
	return Robotics::ImpedanceBuilder<double>()
		.Admittance()
		.Axis()
		.Mass(1.0)
		.Damping(4.0)
		.Stiffness(4.0)
		.Period(0.001);
}>;


using AdmittanceSoft = Robotics::Impedance<+[] {
	return Robotics::ImpedanceBuilder<double>()
		.Admittance()
		.Axis()
		.Mass(2.0)
		.Damping(40.0)
		.Stiffness(100.0)
		.Period(0.001);
}>;


using AdmittanceFloatOverdamped = Robotics::Impedance<+[] {
	return Robotics::ImpedanceBuilder<float>()
		.Admittance()
		.Axis()
		.Mass(0.01f)
		.Damping(40.0f)
		.Stiffness(400.0f)
		.Period(0.1f);
}>;


// The law at one instant, with the numbers worked by hand. Position 0.5 against the reference 1.0 gives a stiffness term of 400 * 0.5 =
// 200; velocity 0.2 against the reference 0 gives a damping term of 40 * 0.2 = 8; the force is -8 + 200 = 192.
void CheckLawValues() {
	Compliance control;
	VHAL_CHECK_NEAR(control.Force(1.0, 0.0, 0.0, 0.5, 0.2), 192.0, 1e-9);

	// The reference acceleration 0.3 adds M_d * 0.3 = 0.6.
	VHAL_CHECK_NEAR(control.Force(1.0, 0.0, 0.3, 0.5, 0.2), 192.6, 1e-9);

	// The reference velocity 0.1 changes the damping term: -40 * (0.2 - 0.1) = -4, so 200 - 4 = 196.
	VHAL_CHECK_NEAR(control.Force(1.0, 0.1, 0.0, 0.5, 0.2), 196.0, 1e-9);
}


// The shaped law differs from the plain law by (m - M_d) * x'' = (3 - 2) * 1.5 = 1.5 at the measured acceleration 1.5.
void CheckShapingDifference() {
	ComplianceShaped control;
	const double atZero = control.ForceShaped(1.0, 0.0, 0.0, 0.5, 0.2, 0.0);
	const double atMeasured = control.ForceShaped(1.0, 0.0, 0.0, 0.5, 0.2, 1.5);
	VHAL_CHECK_NEAR(atZero, 192.0, 1e-9);
	VHAL_CHECK_NEAR(atMeasured - atZero, 1.5, 1e-9);
}


void CheckSaturation() {
	ComplianceSaturated control;
	VHAL_CHECK_NEAR(control.Force(1.0, 0.0, 0.0, 0.5, 0.2), 30.0, 1e-12);
	VHAL_CHECK_NEAR(control.Force(-1.0, 0.0, 0.0, 0.5, 0.2), -30.0, 1e-12);

	// A zero limit is refused and the limit of 30 stays.
	VHAL_CHECK(control.SetSaturation(0.0) == ResultStatus::invalidParameter);
	VHAL_CHECK_NEAR(control.Force(1.0, 0.0, 0.0, 0.5, 0.2), 30.0, 1e-12);
}


void CheckRefusals() {
	Compliance control;
	VHAL_CHECK(control.SetStiffness(0.0) == ResultStatus::invalidParameter);
	VHAL_CHECK(control.SetStiffness(-1.0) == ResultStatus::invalidParameter);
	VHAL_CHECK_NEAR(control.Force(1.0, 0.0, 0.0, 0.5, 0.2), 192.0, 1e-9);

	VHAL_CHECK(control.SetStiffness(300.0) == ResultStatus::ok);
	VHAL_CHECK_NEAR(control.Force(1.0, 0.0, 0.0, 0.5, 0.2), -8.0 + 300.0 * 0.5, 1e-9);
}


// The plant is the mass-spring-damper block of Mechanics/MassSpringDamper.h with m = M_d = 2 and no spring or damper, so its force is
// the actuator force plus f_ext: m x'' = u + f_ext. Its derivative is the block's own, called in the integrator. The target is eq. 11.64,
// and the control law is the plain law (the sensor is not needed).
struct NoBus {
};


void CheckClosedLoopTarget() {
	Compliance control;
	const double forceExternal = 10.0;
	Simulation::MassSpringDamper<double> plantModel(Simulation::MassSpringDamper<double>::Parameters{2.0, 0.0, 0.0});
	std::array<double, 2> state{0.0, 0.0};
	auto plant = [&control, &plantModel, forceExternal](const double* current, double* derivative) {
		const double actuator = control.Force(0.0, 0.0, 0.0, current[0], current[1]);
		plantModel.SetForce(actuator + forceExternal);
		plantModel.Derivative(current, NoBus{}, derivative);
	};

	const double step = 1e-3;
	for (int index = 0; index < 1000; ++index) {
		Simulation::Integrator<double, 2>::Step(state, step, plant);
	}

	const double omega = 10.0;
	const double decay = std::exp(-10.0);
	const double analytic = 0.025 * (1.0 - decay * (std::cos(omega) + std::sin(omega)));

	// The derived bound: 1e-7 m.
	VHAL_CHECK_NEAR(state[0], analytic, 1e-7);
}


// The shaped law with a plant of mass 3. The measured acceleration is the plant's own: the actuator force u satisfies
// m acc = u + f_ext, and with u = (m - M_d) acc + R (R the rest of the law) the plant acceleration is (R + f_ext) / M_d.
// The shaped closed loop then follows the same target as the plain loop with m = M_d.
void CheckShapedClosedLoop() {
	ComplianceShaped control;
	const double forceExternal = 10.0;
	std::array<double, 2> state{0.0, 0.0};
	auto plant = [&control, forceExternal](const double* current, double* derivative) {
		const double rest = control.ForceShaped(0.0, 0.0, 0.0, current[0], current[1], 0.0);
		const double measured = (rest + forceExternal) / 2.0;
		derivative[0] = current[1];
		derivative[1] = measured;
	};

	const double step = 1e-3;
	for (int index = 0; index < 1000; ++index) {
		Simulation::Integrator<double, 2>::Step(state, step, plant);
	}

	const double omega = 10.0;
	const double decay = std::exp(-10.0);
	const double analytic = 0.025 * (1.0 - decay * (std::cos(omega) + std::sin(omega)));

	// The derived bound: 1e-7 m, as for the plain loop.
	VHAL_CHECK_NEAR(state[0], analytic, 1e-7);
}


// The admittance step response to a constant force F = 10 N, from rest: the exact solution of the underdamped case.
double UnderdampedStep(double time) {
	const double decay = std::exp(-10.0 * time);
	return 0.025 * (1.0 - decay * (std::cos(10.0 * time) + std::sin(10.0 * time)));
}


void CheckAdmittanceUnderdamped() {
	Admittance admittance;
	double reference = 0.0;
	for (int index = 1; index <= 1000; ++index) {
		reference = admittance.Step(10.0);
		if (index % 100 == 0) {
			const double time = index * 0.001;

			// The derived bound: 1e-9 (the rounding of the coefficients over 1000 samples).
			VHAL_CHECK_NEAR(reference, UnderdampedStep(time), 1e-9);
		}
	}
}


// M = 1, B = 6, K = 5: the roots are -1 and -5, and F = 5 gives F/K = 1, so x(t) = 1 - (5/4) e^(-t) + (1/4) e^(-5t).
void CheckAdmittanceOverdamped() {
	AdmittanceOverdamped admittance;
	double reference = 0.0;
	for (int index = 1; index <= 1000; ++index) {
		reference = admittance.Step(5.0);
		if (index % 500 == 0) {
			const double time = index * 0.001;
			const double analytic = 1.0 - 1.25 * std::exp(-time) + 0.25 * std::exp(-5.0 * time);

			// The derived bound: 1e-9.
			VHAL_CHECK_NEAR(reference, analytic, 1e-9);
		}
	}
}


// M = 1, B = 4, K = 4: a double root at -2, and F = 4 gives F/K = 1, so x(t) = 1 - e^(-2t) (1 + 2t).
void CheckAdmittanceCritical() {
	AdmittanceCritical admittance;
	double reference = 0.0;
	for (int index = 1; index <= 1000; ++index) {
		reference = admittance.Step(4.0);
		if (index % 500 == 0) {
			const double time = index * 0.001;
			const double analytic = 1.0 - std::exp(-2.0 * time) * (1.0 + 2.0 * time);

			// The derived bound: 1e-9.
			VHAL_CHECK_NEAR(reference, analytic, 1e-9);
		}
	}
}


// A stiffness set at run time gives the same coefficients as the same stiffness in the builder: the setter runs the same closed form.
void CheckAdmittanceSetter() {
	AdmittanceSoft fromBuilder;
	Admittance changed;
	VHAL_CHECK(changed.SetStiffness(100.0) == ResultStatus::ok);

	double builderReference = 0.0;
	double setterReference = 0.0;
	for (int index = 0; index < 500; ++index) {
		builderReference = fromBuilder.Step(1.0);
		setterReference = changed.Step(1.0);
	}

	VHAL_CHECK_NEAR(setterReference, builderReference, 1e-15);
}


// M = 0.01, B = 40, K = 400 in float, with h = 0.1 s: sigma h = 200, past the float range of the exponential (88.7), so the old update
// overflowed to NaN. The roots are -sigma +- omega with sigma = 2000 and omega = sqrt(sigma^2 - K/M) = 1989.97. From rest under F = 400 N
// (F/K = 1) the response is x(t) = 1 - (s2 e^(s1 t) - s1 e^(s2 t)) / (s2 - s1), evaluated here in double at t = n h for n = 1 to 5.
// The derived bound: the float coefficients have a relative error of about 1e-6 (the exponential's bound), and the state is of order 1
// (the velocity of order 4); over five samples the accumulated error is below 1e-5. The test bound is 1e-4.
void CheckAdmittanceFloatOverdampedFarRange() {
	AdmittanceFloatOverdamped admittance;
	const double sigma = 2000.0;
	const double omega = std::sqrt(sigma * sigma - 40000.0);
	const double s1 = -sigma + omega;
	const double s2 = -sigma - omega;
	const double period = static_cast<double>(0.1f);
	for (int index = 1; index <= 5; ++index) {
		const float reference = admittance.Step(400.0f);
		const double time = index * period;
		const double analytic = 1.0 - (s2 * std::exp(s1 * time) - s1 * std::exp(s2 * time)) / (s2 - s1);

		VHAL_CHECK(std::isfinite(reference));
		VHAL_CHECK_NEAR(static_cast<double>(reference), analytic, 1e-4);
	}
}


}


int main() {
	CheckLawValues();
	CheckShapingDifference();
	CheckSaturation();
	CheckRefusals();
	CheckClosedLoopTarget();
	CheckShapedClosedLoop();
	CheckAdmittanceUnderdamped();
	CheckAdmittanceOverdamped();
	CheckAdmittanceCritical();
	CheckAdmittanceSetter();
	CheckAdmittanceFloatOverdampedFarRange();

	return VhalCheck::Finish("TestImpedance");
}
