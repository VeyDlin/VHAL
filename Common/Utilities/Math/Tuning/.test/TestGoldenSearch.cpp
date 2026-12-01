#include <VHAL.h>
#include <Utilities/Math/Tuning/Extremum/Golden.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <cmath>
#include <limits>


// Host tests of the golden-section search, a non-blocking stepper for a maximum. The objective is f(x) = -(x - 0.3)^2 on the bracket
// [0, 1], so the maximum is at 0.3 and the search keeps the maximum inside its bracket.
//
// Method: the golden section keeps the two interior probes at the ratio 1/phi = 0.6180339887498949 of the bracket, so each decision
// multiplies the width by 1/phi (Brent (1973), Algorithms for Minimization without Derivatives, chapter 5, section 4, eq. (4.1), the
// golden point, and Kiefer (1953)). The interior probe that the decision keeps is reused, so one probe is evaluated per decision.
// The first two probes give the first decision, so after R reports there have been R - 1 decisions and the width is (1/phi)^(R - 1).
//
// Bounds, derived before the run:
//   Float width after N decisions. Each decision rounds two positions, each to 2^-24 relative to a value at most 1, so each position
//   is off by at most 2^-24 per decision. An error in a position moves the width by at most one position error, and the error of
//   the width is at most phi per decision of the error before it. The bound is N phi^N 2 2^-24. For N = 10 that is
//   10 * 122.99 * 1.19e-7 = 1.46e-4, and the test bound is 2e-4.
//   Double width after N = 19 decisions: 19 phi^19 2 2^-53 = 19 * 9349 * 2.22e-16 = 3.9e-11, and the bound is 1e-9.
//   The width at the stop is the bound of the stated tolerance: the bracket holds the maximum, so |Best - 0.3| <= width.
//   Float run to a tolerance of 0.01: the decisions needed are ten (phi^-9 = 0.0132 > 0.01 >= phi^-10 = 0.00813), so the stop is at
//   the eleventh report.
//   Double peak with Parabolic: the objective is a quadratic, so the vertex of the three bracket samples is exact up to the rounding of
//   the values. The values are of size 1e-2 near the peak and their rounding is 1e-18, and the points are 1e-3 apart, so the vertex
//   error is about 10 * 1e-18 / 1e-3 = 1e-14, and the bound is 1e-9. The sample alone is off by up to 1e-3, so the bound has teeth.
//   Flat objective with a margin: every decision is a tie, so the stop is at the MaxTies-th decision, which is report MaxTies + 1.
//   Degenerate tolerance: a width of float resolution can not be reached by a tolerance check, so the search ends when the two
//   interior probes meet (the collapse), within about 40 decisions in float.


namespace {


constexpr double inversePhi = 0.6180339887498949;


template<std::floating_point RealType>
RealType Peak(RealType x) {
	const RealType offset = x - RealType(0.3);
	return -offset * offset;
}


template<typename Search, std::floating_point RealType>
void Drive(Search& search, uint32 reports) {
	for (uint32 index = 0; index < reports; index = index + 1) {
		const RealType probe = search.Request();
		search.Report(Peak<RealType>(probe));
	}
}


void CheckFloatWidth() {
	using Plain = Tuning::GoldenSearch<+[] {
		return Tuning::GoldenSearchBuilder<float>()
			.Bracket(0.0f, 1.0f)
			.Tolerance(0.001f);
	}>;

	Plain search;
	Drive<Plain, float>(search, 11);
	VHAL_CHECK(!search.Done());
	VHAL_CHECK(std::fabs(static_cast<double>(search.Width()) - std::pow(inversePhi, 10.0)) <= 2e-4);
}


void CheckDoubleWidth() {
	using Plain = Tuning::GoldenSearch<+[] {
		return Tuning::GoldenSearchBuilder<double>()
			.Bracket(0.0, 1.0)
			.Tolerance(1e-5);
	}>;

	Plain search;
	Drive<Plain, double>(search, 20);
	VHAL_CHECK(!search.Done());
	VHAL_CHECK(std::fabs(search.Width() - std::pow(inversePhi, 19.0)) <= 1e-9);
}


void CheckFloatStopAtTolerance() {
	using Plain = Tuning::GoldenSearch<+[] {
		return Tuning::GoldenSearchBuilder<float>()
			.Bracket(0.0f, 1.0f)
			.Tolerance(0.01f);
	}>;

	Plain search;
	uint32 reports = 0;
	while (!search.Done() && reports < 100) {
		const float probe = search.Request();
		search.Report(Peak<float>(probe));
		reports = reports + 1;
	}
	VHAL_CHECK(search.Done());
	VHAL_CHECK(reports == 11);
	VHAL_CHECK(std::fabs(static_cast<double>(search.Best()) - 0.3) <= 0.01 + 1e-6);
}


void CheckDoubleParabolicVertex() {
	using Fitted = Tuning::GoldenSearch<+[] {
		return Tuning::GoldenSearchBuilder<double>()
			.Bracket(0.0, 1.0)
			.Tolerance(1e-3)
			.Parabolic();
	}>;

	Fitted search;
	uint32 reports = 0;
	while (!search.Done() && reports < 100) {
		const double probe = search.Request();
		search.Report(Peak<double>(probe));
		reports = reports + 1;
	}
	VHAL_CHECK(search.Done());
	VHAL_CHECK(std::fabs(search.Best() - 0.3) <= 1e-9);
}


// Every decision is a tie. R reports make R - 1 decisions, so the stop is at the MaxTies-th decision, which is report MaxTies + 1.
void CheckFlatTies() {
	using Flat = Tuning::GoldenSearch<+[] {
		return Tuning::GoldenSearchBuilder<float>()
			.Bracket(0.0f, 1.0f)
			.Tolerance(0.001f)
			.NoiseMargin(0.1f)
			.MaxTies(4);
	}>;

	Flat search;
	for (uint32 index = 0; index < 4; index = index + 1) {
		search.Request();
		search.Report(1.0f);
	}
	VHAL_CHECK(!search.Done());

	search.Request();
	search.Report(1.0f);
	VHAL_CHECK(search.Done());
	VHAL_CHECK(search.Best() >= 0.0f && search.Best() <= 1.0f);
}


// The protocol: a report needs a request, a NaN or an infinity is refused and keeps the probe, and a request after the stop gives the best.
void CheckProtocol() {
	using Plain = Tuning::GoldenSearch<+[] {
		return Tuning::GoldenSearchBuilder<float>()
			.Bracket(0.0f, 1.0f)
			.Tolerance(0.01f);
	}>;

	Plain search;
	VHAL_CHECK(search.Report(0.0f) == ResultStatus::invalidParameter);

	const float first = search.Request();
	VHAL_CHECK(search.Request() == first);

	const float nan = std::numeric_limits<float>::quiet_NaN();
	const float infinity = std::numeric_limits<float>::infinity();
	VHAL_CHECK(search.Report(nan) == ResultStatus::invalidParameter);
	VHAL_CHECK(search.Report(infinity) == ResultStatus::invalidParameter);
	VHAL_CHECK(search.Request() == first);
	VHAL_CHECK(search.Report(Peak<float>(first)) == ResultStatus::ok);
}


void CheckAfterDone() {
	using Plain = Tuning::GoldenSearch<+[] {
		return Tuning::GoldenSearchBuilder<float>()
			.Bracket(0.0f, 1.0f)
			.Tolerance(0.01f);
	}>;

	Plain search;
	uint32 reports = 0;
	while (!search.Done() && reports < 100) {
		const float probe = search.Request();
		search.Report(Peak<float>(probe));
		reports = reports + 1;
	}
	VHAL_CHECK(search.Done());
	const float best = search.Best();
	VHAL_CHECK(search.Request() == best);
	VHAL_CHECK(search.Report(0.0f) == ResultStatus::invalidParameter);
}


// The tolerance below the float resolution: the search still ends, when the two interior probes meet.
void CheckCollapse() {
	using Tiny = Tuning::GoldenSearch<+[] {
		return Tuning::GoldenSearchBuilder<float>()
			.Bracket(0.0f, 1.0f)
			.Tolerance(1e-30f)
			.Parabolic();
	}>;

	Tiny search;
	uint32 reports = 0;
	while (!search.Done() && reports < 200) {
		const float probe = search.Request();
		search.Report(Peak<float>(probe));
		reports = reports + 1;
	}
	VHAL_CHECK(search.Done());
	VHAL_CHECK(std::fabs(static_cast<double>(search.Best()) - 0.3) <= 1e-3);
}


}


int main() {
	CheckFloatWidth();
	CheckDoubleWidth();
	CheckFloatStopAtTolerance();
	CheckDoubleParabolicVertex();
	CheckFlatTies();
	CheckProtocol();
	CheckAfterDone();
	CheckCollapse();
	return VhalCheck::Finish("TestGoldenSearch");
}
