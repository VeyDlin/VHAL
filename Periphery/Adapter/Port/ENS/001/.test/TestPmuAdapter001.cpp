#include <VHAL.h>
#include <Ens001Sim.h>
#include <VhalCheck.h>
#include <Adapter/Port/ENS/001/PMUAdapter001.h>

#include <vector>


namespace {


// PMU_CTRL: bit 0 LVD enable, bits 3:1 LVD threshold, bit 4 bandgap buffer (shared with the boost converter), bit 5 temperature
// protection, bit 6 LVD status, bit 7 temperature alert.
constexpr uint32 LvdEnableBit = 1u << 0;
constexpr uint32 ThresholdBit = 1u << 2;
constexpr uint32 BandgapBit = 1u << 4;
constexpr uint32 TemperatureEnableBit = 1u << 5;
constexpr uint32 OutsideBit = 1u << 8;


void ResetRegisters() {
	simAnac = {};
}


// Deinitialization clears the LVD and temperature bits the adapter switched on. The bits that were set outside the adapter, the
// threshold field and bit 8 here, stay set.
void TestDeinitializationClearsOnlyBitsItSwitchedOn() {
	ResetRegisters();
	PMUAdapter001 pmu(&simAnac);
	simAnac.PMU_CTRL |= ThresholdBit | OutsideBit;
	pmu.EnableLvd(true);
	pmu.EnableTemperatureProtection(true);
	pmu.EnableBandgap(true);
	VHAL_CHECK_EQ(simAnac.PMU_CTRL & (LvdEnableBit | TemperatureEnableBit | BandgapBit),
		LvdEnableBit | TemperatureEnableBit | BandgapBit);

	VHAL_CHECK(pmu.Deinitialization() == ResultStatus::ok);
	VHAL_CHECK_EQ(simAnac.PMU_CTRL & LvdEnableBit, 0);
	VHAL_CHECK_EQ(simAnac.PMU_CTRL & TemperatureEnableBit, 0);
	VHAL_CHECK_EQ(simAnac.PMU_CTRL & ThresholdBit, ThresholdBit);
	VHAL_CHECK_EQ(simAnac.PMU_CTRL & OutsideBit, OutsideBit);
}


// The bandgap buffer is shared with the boost converter, so Deinitialization keeps it set even though the adapter switched it on.
void TestBandgapBufferStaysSet() {
	ResetRegisters();
	PMUAdapter001 pmu(&simAnac);
	pmu.EnableBandgap(true);

	VHAL_CHECK(pmu.Deinitialization() == ResultStatus::ok);
	VHAL_CHECK_EQ(simAnac.PMU_CTRL & BandgapBit, BandgapBit);
}


// Bits that another user set, and that the adapter did not switch on, stay set through Deinitialization().
void TestBitNotSwitchedOnByAdapterStaysSet() {
	ResetRegisters();
	PMUAdapter001 pmu(&simAnac);
	simAnac.PMU_CTRL |= LvdEnableBit | TemperatureEnableBit;

	VHAL_CHECK(pmu.Deinitialization() == ResultStatus::ok);
	VHAL_CHECK_EQ(simAnac.PMU_CTRL & (LvdEnableBit | TemperatureEnableBit), LvdEnableBit | TemperatureEnableBit);
}


// The before-hook runs while the LVD is still enabled, and the after-hook runs once the port has cleared its bits.
void TestHooksRunInOrder() {
	ResetRegisters();
	PMUAdapter001 pmu(&simAnac);
	pmu.EnableLvd(true);
	std::vector<int> order;
	uint32 lvdInBeforeHook = 0;
	uint32 lvdInAfterHook = LvdEnableBit;
	pmu.beforePeripheryDeinitialization = [&order, &lvdInBeforeHook]() -> ResultStatus {
		order.push_back(1);
		lvdInBeforeHook = simAnac.PMU_CTRL & LvdEnableBit;
		return ResultStatus::ok;
	};
	pmu.afterPeripheryDeinitialization = [&order, &lvdInAfterHook]() -> ResultStatus {
		order.push_back(3);
		lvdInAfterHook = simAnac.PMU_CTRL & LvdEnableBit;
		return ResultStatus::ok;
	};

	VHAL_CHECK(pmu.Deinitialization() == ResultStatus::ok);
	VHAL_CHECK_EQ(lvdInBeforeHook, LvdEnableBit);
	VHAL_CHECK_EQ(lvdInAfterHook, 0);
	VHAL_CHECK(order == std::vector<int>({1, 3}));
}


// A before-hook that fails leaves every bit as it is.
void TestFailingBeforeHookChangesNothing() {
	ResetRegisters();
	PMUAdapter001 pmu(&simAnac);
	pmu.EnableLvd(true);
	pmu.EnableTemperatureProtection(true);
	uint32 control = simAnac.PMU_CTRL;
	pmu.beforePeripheryDeinitialization = []() -> ResultStatus {
		return ResultStatus::error;
	};

	VHAL_CHECK(pmu.Deinitialization() == ResultStatus::error);
	VHAL_CHECK_EQ(simAnac.PMU_CTRL, control);
}


// The destructor clears the bits the adapter switched on, and no others.
void TestDestructorClearsBitsItSwitchedOn() {
	ResetRegisters();
	{
		PMUAdapter001 pmu(&simAnac);
		pmu.EnableLvd(true);
		pmu.EnableTemperatureProtection(true);
		simAnac.PMU_CTRL |= OutsideBit;
	}

	VHAL_CHECK_EQ(simAnac.PMU_CTRL & (LvdEnableBit | TemperatureEnableBit), 0);
	VHAL_CHECK_EQ(simAnac.PMU_CTRL & OutsideBit, OutsideBit);
}


// The destructor does nothing when the adapter has switched on no bit: with an empty mask the register is left as it is.
void TestDestructorWithEmptyMaskLeavesRegister() {
	ResetRegisters();
	{
		PMUAdapter001 pmu(&simAnac);
		simAnac.PMU_CTRL = LvdEnableBit | BandgapBit;
	}

	VHAL_CHECK_EQ(simAnac.PMU_CTRL, LvdEnableBit | BandgapBit);
}


// After a Deinitialization() the adapter has no bits left to clear, so its destructor leaves a bit set outside it alone.
void TestDestructorAfterDeinitializationLeavesRegister() {
	ResetRegisters();
	{
		PMUAdapter001 pmu(&simAnac);
		pmu.EnableLvd(true);
		VHAL_CHECK(pmu.Deinitialization() == ResultStatus::ok);
		simAnac.PMU_CTRL = LvdEnableBit;
	}

	VHAL_CHECK_EQ(simAnac.PMU_CTRL, LvdEnableBit);
}


}


int main() {
	TestDeinitializationClearsOnlyBitsItSwitchedOn();
	TestBandgapBufferStaysSet();
	TestBitNotSwitchedOnByAdapterStaysSet();
	TestHooksRunInOrder();
	TestFailingBeforeHookChangesNothing();
	TestDestructorClearsBitsItSwitchedOn();
	TestDestructorWithEmptyMaskLeavesRegister();
	TestDestructorAfterDeinitializationLeavesRegister();

	return VhalCheck::Finish("TestPmuAdapter001");
}
