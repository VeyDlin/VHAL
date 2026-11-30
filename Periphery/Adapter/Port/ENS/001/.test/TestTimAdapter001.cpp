#include <VHAL.h>
#include <Ens001Sim.h>
#include <VhalCheck.h>
#include <Adapter/Port/ENS/001/TIMAdapter001.h>


namespace {


void ResetRegisters() {
	simTimer0 = {};
	simSyscon = {};
}


// Exposes the prescaler the adapter has stored.
class TIMProbe : public TIMAdapter001 {
public:
	using TIMAdapter001::TIMAdapter001;

	uint32 StoredPrescaler() const {
		return parameters.prescaler;
	}
};


// The timer has no prescaler register: a zero prescaler is the only value it runs at, so zero is accepted.
void TestZeroPrescalerIsAccepted() {
	ResetRegisters();
	TIMProbe timer(CMSDK_TIMER0, 32000000);

	VHAL_CHECK(timer.SetPrescaler(0) == ResultStatus::ok);
	VHAL_CHECK_EQ(timer.StoredPrescaler(), 0);
}


// A non-zero prescaler cannot be applied, so it is refused with a status and the stored prescaler stays zero.
void TestNonZeroPrescalerIsRefused() {
	ResetRegisters();
	TIMProbe timer(CMSDK_TIMER0, 32000000);

	VHAL_CHECK(timer.SetPrescaler(1) == ResultStatus::notSupported);
	VHAL_CHECK_EQ(timer.StoredPrescaler(), 0);
}


}


int main() {
	TestZeroPrescalerIsAccepted();
	TestNonZeroPrescalerIsRefused();

	return VhalCheck::Finish("TestTimAdapter001");
}
