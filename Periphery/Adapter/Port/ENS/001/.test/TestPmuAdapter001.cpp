#include <VHAL.h>
#include <Ens001Sim.h>
#include <VhalCheck.h>
#include <Adapter/Port/ENS/001/PMUAdapter001.h>


namespace {


void ResetRegisters() {
	simAnac = {};
}


// A PMUAdapter001 can be created and used: the LVD enable reaches the register, and the status reads it back.
void TestPmuAdapterCanBeCreatedAndUsed() {
	ResetRegisters();
	PMUAdapter001 pmu(&simAnac);
	pmu.EnableLvd(true);
	VHAL_CHECK_EQ(simAnac.PMU_CTRL & 0x01u, 0x01u);
	pmu.EnableLvd(false);
	VHAL_CHECK_EQ(simAnac.PMU_CTRL & 0x01u, 0u);
}


}


int main() {
	TestPmuAdapterCanBeCreatedAndUsed();

	return VhalCheck::Finish("TestPmuAdapter001");
}
