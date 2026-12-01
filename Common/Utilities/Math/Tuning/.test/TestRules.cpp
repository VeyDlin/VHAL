#include <VHAL.h>
#include <Utilities/Math/Tuning/Rule.h>
#include <VhalCheck.h>


// Host tests of the tuning rules. The expected values are the closed forms of the charts as restated (Co, Michigan Technological
// University, the Ziegler-Nichols and Tyreus-Luyben chart) and of the SIMC rule of Skogestad (2003), eqs. (23) and (24), with the
// series form converted to the parallel form by the coefficient match in the header comment of Rule.h.
//
// Bound, derived before the run: each rule evaluates at most four float operations on values of magnitude at most 5, so each
// result carries at most four roundings of 2^-24 relative; the bound is 4 * 2^-24 * 5 < 2e-6, and the test uses 2e-6 absolute for
// float, the derived bound. The double form uses 1e-12.


namespace {


// The chart as restated, with Ku = 4 and Pu = 10. Each expected value is the closed form in the parallel form.
void CheckZieglerNichols() {
	const double ku = 4.0;
	const double pu = 10.0;

	Tuning::Gains<float, Tuning::Form::P> p = Tuning::Rule::ZieglerNichols<float, Tuning::Form::P>(4.0f, 10.0f);
	VHAL_CHECK_NEAR(p.proportional, ku / 2.0, 2e-6);
	VHAL_CHECK_NEAR(p.integral, 0.0, 2e-6);
	VHAL_CHECK_NEAR(p.derivative, 0.0, 2e-6);

	Tuning::Gains<float, Tuning::Form::PI> pi = Tuning::Rule::ZieglerNichols<float, Tuning::Form::PI>(4.0f, 10.0f);
	VHAL_CHECK_NEAR(pi.proportional, ku / 2.2, 2e-6);
	VHAL_CHECK_NEAR(pi.integral, (ku / 2.2) / (pu / 1.2), 2e-6);
	VHAL_CHECK_NEAR(pi.derivative, 0.0, 2e-6);

	Tuning::Gains<float> pid = Tuning::Rule::ZieglerNichols<float, Tuning::Form::PID>(4.0f, 10.0f);
	VHAL_CHECK_NEAR(pid.proportional, ku / 1.7, 2e-6);
	VHAL_CHECK_NEAR(pid.integral, (ku / 1.7) / (pu / 2.0), 2e-6);
	VHAL_CHECK_NEAR(pid.derivative, (ku / 1.7) * (pu / 8.0), 2e-6);
}


void CheckTyreusLuyben() {
	const double ku = 4.0;
	const double pu = 10.0;

	Tuning::Gains<float, Tuning::Form::PI> pi = Tuning::Rule::TyreusLuyben<float, Tuning::Form::PI>(4.0f, 10.0f);
	VHAL_CHECK_NEAR(pi.proportional, ku / 3.2, 2e-6);
	VHAL_CHECK_NEAR(pi.integral, (ku / 3.2) / (2.2 * pu), 2e-6);
	VHAL_CHECK_NEAR(pi.derivative, 0.0, 2e-6);

	Tuning::Gains<float> pid = Tuning::Rule::TyreusLuyben<float, Tuning::Form::PID>(4.0f, 10.0f);
	VHAL_CHECK_NEAR(pid.proportional, ku / 2.2, 2e-6);
	VHAL_CHECK_NEAR(pid.integral, (ku / 2.2) / (2.2 * pu), 2e-6);
	VHAL_CHECK_NEAR(pid.derivative, (ku / 2.2) * (pu / 6.3), 2e-6);
}


// Skogestad (2003) eq. (23) and (24), PI form: Kc = tau1 / (K (tauc + theta)), tauI = min(tau1, 4 (tauc + theta)), Kp = Kc,
// Ki = Kc / tauI. The two models hit the two branches of the minimum.
void CheckSimc() {
	Tuning::Fopdt<float> slow(1.0f, 10.0f, 1.0f);
	Tuning::Gains<float, Tuning::Form::PI> first = Tuning::Rule::Simc<float, Tuning::Form::PI>(slow, 1.0f);
	VHAL_CHECK_NEAR(first.proportional, 10.0 / (1.0 * (1.0 + 1.0)), 2e-6);
	VHAL_CHECK_NEAR(first.integral, (10.0 / 2.0) / 8.0, 2e-6);
	VHAL_CHECK_NEAR(first.derivative, 0.0, 2e-6);

	Tuning::Fopdt<float> fast(2.0f, 2.0f, 1.0f);
	Tuning::Gains<float, Tuning::Form::PI> second = Tuning::Rule::Simc<float, Tuning::Form::PI>(fast, 1.0f);
	VHAL_CHECK_NEAR(second.proportional, 2.0 / (2.0 * (1.0 + 1.0)), 2e-6);
	VHAL_CHECK_NEAR(second.integral, (0.5) / 2.0, 2e-6);
	VHAL_CHECK_NEAR(second.derivative, 0.0, 2e-6);
}


void CheckDouble() {
	Tuning::Gains<double> pid = Tuning::Rule::ZieglerNichols<double, Tuning::Form::PID>(4.0, 10.0);
	VHAL_CHECK_NEAR(pid.proportional, 4.0 / 1.7, 1e-12);
	VHAL_CHECK_NEAR(pid.derivative, (4.0 / 1.7) * (10.0 / 8.0), 1e-12);
}


}


int main() {
	CheckZieglerNichols();
	CheckTyreusLuyben();
	CheckSimc();
	CheckDouble();
	return VhalCheck::Finish("TestRules");
}
