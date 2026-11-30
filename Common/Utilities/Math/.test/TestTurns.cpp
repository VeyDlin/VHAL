#include <Utilities/Math/FOC/LoopState.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/Turns.h>
#include <VhalCheck.h>


// Host tests of Turns::WrapTurns: the short way round a cycle on float, double and IQ, and the FOC spelling of the same function.


namespace {


template<RealType T>
void CheckWrap() {
	VHAL_CHECK(Turns::WrapTurns(T(0.25)) == T(0.25));
	VHAL_CHECK(Turns::WrapTurns(T(-0.25)) == T(-0.25));
	VHAL_CHECK(Turns::WrapTurns(T(0.5)) == T(0.5));
	VHAL_CHECK(Turns::WrapTurns(T(-0.5)) == T(-0.5));
	VHAL_CHECK(Turns::WrapTurns(T(0.75)) == T(-0.25));
	VHAL_CHECK(Turns::WrapTurns(T(-0.75)) == T(0.25));
	VHAL_CHECK(Turns::WrapTurns(T(1.0)) == T(0.0));
}


}


int main() {
	CheckWrap<float>();
	CheckWrap<double>();
	CheckWrap<iq24>();

	// The FOC spelling is the same function.
	VHAL_CHECK(FOC::WrapTurns(0.75f) == -0.25f);

	return VhalCheck::Finish("TestTurns");
}
