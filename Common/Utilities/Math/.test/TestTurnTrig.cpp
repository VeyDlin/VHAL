#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/TurnTrig.h>
#include <VhalCheck.h>
#include <cmath>
#include <numbers>


// Host checks of TurnTrig, the sine, cosine and two-argument arctangent of an angle in turns.
//
// The float sine and cosine are those of Trig.h at 2 pi times the turns, whose absolute error is at most 9.5e-8 rad (stated in
// Trig.h); the double takes the library. The float arctangent is that of Trig.h, whose bound is 5e-7 rad, and a turn is that value
// divided by 2 pi. Each bound below adds the rounding of the angle: a turn of at most one gives an angle of at most 6.29 rad, so the
// rounded product moves the sine by at most 6.29 * 2^-24 = 3.8e-7, and the arctangent by 1 / (2 pi) of its radian bound, 8.0e-8. The
// sums are 8.8e-7 for the float sine and cosine, rounded up to 1e-6, and 1.1e-7 for the float arctangent, rounded up to 2e-7. The
// double roundings are below 1e-15. The IQ tables are exact at the quarter turns: the table is one at a quarter and zero at zero and
// a half, and a quarter turn is a power of two in the raw value.
namespace {


constexpr double twoPi = 2.0 * std::numbers::pi;


void CheckFloatTurnFunctions() {
	const float turns[6] = {0.0f, 0.125f, 0.25f, 0.5f, 0.75f, 1.0f};
	for (const float turn : turns) {
		const double exact = static_cast<double>(turn);
		VHAL_CHECK_NEAR(TurnTrig::Sin<float>(turn), std::sin(twoPi * exact), 1e-6);
		VHAL_CHECK_NEAR(TurnTrig::Cos<float>(turn), std::cos(twoPi * exact), 1e-6);
	}

	const float dirs[8][2] = { {1.0f, 0.0f}, {0.0f, 1.0f}, {-1.0f, 0.0f}, {0.0f, -1.0f},
		{1.0f, 1.0f}, {-1.0f, -1.0f}, {1.0f, -1.0f}, {-1.0f, 1.0f} };
	for (const float* dir : dirs) {
		const double y = static_cast<double>(dir[0]);
		const double x = static_cast<double>(dir[1]);
		VHAL_CHECK_NEAR(TurnTrig::Atan2<float>(dir[0], dir[1]), std::atan2(y, x) / twoPi, 2e-7);
	}
}


void CheckDoubleTurnFunctions() {
	const double turns[6] = {0.0, 0.125, 0.25, 0.5, 0.75, 1.0};
	for (const double turn : turns) {
		VHAL_CHECK_NEAR(TurnTrig::Sin<double>(turn), std::sin(twoPi * turn), 1e-15);
		VHAL_CHECK_NEAR(TurnTrig::Cos<double>(turn), std::cos(twoPi * turn), 1e-15);
	}

	const double dirs[8][2] = { {1.0, 0.0}, {0.0, 1.0}, {-1.0, 0.0}, {0.0, -1.0},
		{1.0, 1.0}, {-1.0, -1.0}, {1.0, -1.0}, {-1.0, 1.0} };
	for (const double* dir : dirs) {
		VHAL_CHECK_NEAR(TurnTrig::Atan2<double>(dir[0], dir[1]), std::atan2(dir[0], dir[1]) / twoPi, 1e-15);
	}
}


// The quarter turns of the IQ table are exact: zero, one, zero and minus one for the sine at 0, 1/4, 1/2 and 3/4 turn, and the cosine
// shifted by a quarter turn.
void CheckIqQuarterTurns() {
	VHAL_CHECK(TurnTrig::Sin<iq24>(iq24(0.0f)) == iq24(0.0f));
	VHAL_CHECK(TurnTrig::Sin<iq24>(iq24(0.25f)) == iq24(1.0f));
	VHAL_CHECK(TurnTrig::Sin<iq24>(iq24(0.5f)) == iq24(0.0f));
	VHAL_CHECK(TurnTrig::Sin<iq24>(iq24(0.75f)) == iq24(-1.0f));

	VHAL_CHECK(TurnTrig::Cos<iq24>(iq24(0.0f)) == iq24(1.0f));
	VHAL_CHECK(TurnTrig::Cos<iq24>(iq24(0.25f)) == iq24(0.0f));
	VHAL_CHECK(TurnTrig::Cos<iq24>(iq24(0.5f)) == iq24(-1.0f));
	VHAL_CHECK(TurnTrig::Cos<iq24>(iq24(0.75f)) == iq24(0.0f));
}


}


int main() {
	CheckFloatTurnFunctions();
	CheckDoubleTurnFunctions();
	CheckIqQuarterTurns();
	return VhalCheck::Finish("TestTurnTrig");
}
