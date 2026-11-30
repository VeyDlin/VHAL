#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/Setters.h>
#include <VhalCheck.h>


// Host tests of Setters.h: which value types a setter takes, the range check of a value, the conversion of a checked value, and the
// freeze state. The IQ range is 2^31 / 2^24 = 128 (NumberRange), so 128 is the largest magnitude an iq24 holds.


static_assert(Setters::SetterValue<float, iq24>);
static_assert(Setters::SetterValue<iq24, iq24>);
static_assert(!Setters::SetterValue<double, iq24>);
static_assert(Setters::SetterValue<double, float>);
static_assert(Setters::SetterValue<double, double>);
static_assert(!Setters::SetterValue<int, float>);


int main() {
	VHAL_CHECK(Setters::ValueFits<iq24>(127.0f));
	VHAL_CHECK(Setters::ValueFits<iq24>(-128.0f));
	VHAL_CHECK(!Setters::ValueFits<iq24>(129.0f));
	VHAL_CHECK(!Setters::ValueFits<iq24>(-200.0f));
	VHAL_CHECK(Setters::ValueFits<iq24>(iq24::FromRaw(1)));
	VHAL_CHECK(Setters::ValueFits<float>(1.0e30f));
	VHAL_CHECK(Setters::ValueFits<double>(1.0e30));

	VHAL_CHECK(Setters::ToNumber<iq24>(0.5f).raw == 8388608);
	VHAL_CHECK(Setters::ToNumber<iq24>(iq24::FromRaw(-3)).raw == -3);
	VHAL_CHECK(Setters::ToNumber<float>(0.25) == 0.25f);

	Setters::FreezeState freeze;
	VHAL_CHECK(!freeze.frozen);

	return VhalCheck::Finish("TestSetters");
}
