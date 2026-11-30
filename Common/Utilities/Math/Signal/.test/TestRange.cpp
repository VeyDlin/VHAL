#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/PID/Controller.h>
#include <Utilities/Math/Signal/Range.h>
#include <VhalCheck.h>
#include <type_traits>


// PID's Range is the shared Signal::Range: the alias names the same type, so a PID user spells it as before.
static_assert(std::is_same_v<PID::Range<float>, Signal::Range<float>>);
static_assert(std::is_same_v<PID::Range<iq24>, Signal::Range<iq24>>);


int main() {
	Signal::Range<float> range{ -1.0f, 1.0f };
	VHAL_CHECK(range.minimum == -1.0f);
	VHAL_CHECK(range.maximum == 1.0f);

	PID::Range<float> alias{ 0.0f, 2.0f };
	VHAL_CHECK(alias.minimum == 0.0f);
	VHAL_CHECK(alias.maximum == 2.0f);

	return VhalCheck::Finish("TestRange");
}
