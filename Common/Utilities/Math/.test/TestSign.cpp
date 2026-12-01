#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/MathUtilities.h>
#include <VhalCheck.h>


// Host tests of MathUtilities::Sign: -1, 0 or 1 in the type of the value, on integers, float, double and IQ.


namespace {


template<typename T>
void CheckSign() {
	VHAL_CHECK(MathUtilities::Sign(T(3)) == T(1));
	VHAL_CHECK(MathUtilities::Sign(T(-3)) == T(-1));
	VHAL_CHECK(MathUtilities::Sign(T(0)) == T(0));
}


}


int main() {
	CheckSign<int>();
	CheckSign<float>();
	CheckSign<double>();
	CheckSign<iq24>();

	// A tiny value keeps its sign: the sign does not depend on the magnitude.
	VHAL_CHECK(MathUtilities::Sign(-1.0e-30f) == -1.0f);
	VHAL_CHECK(MathUtilities::Sign(iq24::FromRaw(-1)) == iq24::FromRaw(-(1 << 24)));
	VHAL_CHECK(MathUtilities::Sign(iq24::FromRaw(1)) == iq24::FromRaw(1 << 24));

	return VhalCheck::Finish("TestSign");
}
