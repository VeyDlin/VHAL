#include <VHAL.h>
#include <Ens001Sim.h>
#include <VhalCheck.h>
#include <Adapter/Port/ENS/001/COMPAdapter001.h>

#include <vector>


namespace {


// COMPx_CTRL: bit 0 enable, bit 1 positive input, bits 3:2 negative input, bits 6:4 VREF, bit 7 COMP_REF_EN (shared by both
// comparators), bit 8 output level (read-only).
constexpr uint32 EnableBit = 1u << 0;
constexpr uint32 OwnSettingsMask = 0x7Fu;
constexpr uint32 SharedRefEnableBit = 1u << 7;


void ResetRegisters() {
	simAnac = {};
}


// Deinitialization turns the comparator off: its enable and its own input and VREF selections are cleared. The shared COMP_REF_EN
// bit and the other comparator are left as they were.
void TestDeinitializationTurnsComparatorOffAndKeepsSharedBits() {
	ResetRegisters();
	COMPAdapter001 comp(&simAnac, COMPAdapter001::Instance::Comparator0);
	VHAL_CHECK(comp.SetParameters({}) == ResultStatus::ok);
	VHAL_CHECK_EQ(simAnac.COMP0_CTRL & EnableBit, EnableBit);
	simAnac.COMP0_CTRL |= SharedRefEnableBit | (0x5u << 4);
	simAnac.COMP1_CTRL = EnableBit | (1u << 1);

	VHAL_CHECK(comp.Deinitialization() == ResultStatus::ok);
	VHAL_CHECK_EQ(simAnac.COMP0_CTRL & OwnSettingsMask, 0);
	VHAL_CHECK_EQ(simAnac.COMP0_CTRL & SharedRefEnableBit, SharedRefEnableBit);
	VHAL_CHECK_EQ(simAnac.COMP1_CTRL, EnableBit | (1u << 1));
}


// Every status operation refuses with noInit once deinitialized, and leaves the block as it is. A following SetParameters() works
// again and enables the comparator.
void TestDeinitializedRefusesAndRestores() {
	ResetRegisters();
	COMPAdapter001 comp(&simAnac, COMPAdapter001::Instance::Comparator0);
	VHAL_CHECK(comp.SetParameters({}) == ResultStatus::ok);
	VHAL_CHECK(comp.Deinitialization() == ResultStatus::ok);
	uint32 control = simAnac.COMP0_CTRL;

	VHAL_CHECK(comp.Enable() == ResultStatus::noInit);
	VHAL_CHECK(comp.Disable() == ResultStatus::noInit);
	VHAL_CHECK(comp.SetInputPlus(COMPAdapter001::PositiveInput::VIP1) == ResultStatus::noInit);
	VHAL_CHECK(comp.SetInputMinus(COMPAdapter001::NegativeInput::VREF) == ResultStatus::noInit);
	VHAL_CHECK(comp.SetOutputPolarity(COMPAdapter001::OutputPolarity::Inverted) == ResultStatus::noInit);
	VHAL_CHECK(comp.SetTriggerMode(COMPAdapter001::TriggerMode::None) == ResultStatus::noInit);
	VHAL_CHECK_EQ(simAnac.COMP0_CTRL, control);

	VHAL_CHECK(comp.SetParameters({}) == ResultStatus::ok);
	VHAL_CHECK_EQ(simAnac.COMP0_CTRL & EnableBit, EnableBit);
	VHAL_CHECK(comp.Disable() == ResultStatus::ok);
	VHAL_CHECK_EQ(simAnac.COMP0_CTRL & EnableBit, 0);
}


// A before-hook that fails leaves the comparator running: nothing is changed, and the state stays initialized.
void TestFailingBeforeHookChangesNothing() {
	ResetRegisters();
	COMPAdapter001 comp(&simAnac, COMPAdapter001::Instance::Comparator0);
	VHAL_CHECK(comp.SetParameters({}) == ResultStatus::ok);
	uint32 control = simAnac.COMP0_CTRL;
	comp.beforePeripheryDeinitialization = []() -> ResultStatus {
		return ResultStatus::error;
	};

	VHAL_CHECK(comp.Deinitialization() == ResultStatus::error);
	VHAL_CHECK_EQ(simAnac.COMP0_CTRL, control);
	VHAL_CHECK(comp.Enable() == ResultStatus::ok);
}


// The before-hook runs while the comparator is still enabled, and the after-hook runs once the port has turned it off.
void TestHooksRunInOrder() {
	ResetRegisters();
	COMPAdapter001 comp(&simAnac, COMPAdapter001::Instance::Comparator0);
	VHAL_CHECK(comp.SetParameters({}) == ResultStatus::ok);
	std::vector<int> order;
	uint32 enableInBeforeHook = 0;
	uint32 enableInAfterHook = 0xFF;
	comp.beforePeripheryDeinitialization = [&order, &enableInBeforeHook]() -> ResultStatus {
		order.push_back(1);
		enableInBeforeHook = simAnac.COMP0_CTRL & EnableBit;
		return ResultStatus::ok;
	};
	comp.afterPeripheryDeinitialization = [&order, &enableInAfterHook]() -> ResultStatus {
		order.push_back(3);
		enableInAfterHook = simAnac.COMP0_CTRL & EnableBit;
		return ResultStatus::ok;
	};

	VHAL_CHECK(comp.Deinitialization() == ResultStatus::ok);
	VHAL_CHECK_EQ(enableInBeforeHook, EnableBit);
	VHAL_CHECK_EQ(enableInAfterHook, 0);
	VHAL_CHECK(order == std::vector<int>({1, 3}));
}


// The destructor turns an initialized comparator off.
void TestDestructorStopsInitializedComparator() {
	ResetRegisters();
	{
		COMPAdapter001 comp(&simAnac, COMPAdapter001::Instance::Comparator0);
		VHAL_CHECK(comp.SetParameters({}) == ResultStatus::ok);
	}

	VHAL_CHECK_EQ(simAnac.COMP0_CTRL & EnableBit, 0);
}


// The destructor of a comparator that was never initialized does not touch the block.
void TestDestructorLeavesNeverInitializedComparator() {
	ResetRegisters();
	{
		COMPAdapter001 comp(&simAnac, COMPAdapter001::Instance::Comparator0);
		simAnac.COMP0_CTRL = EnableBit | (1u << 1);
	}

	VHAL_CHECK_EQ(simAnac.COMP0_CTRL, EnableBit | (1u << 1));
}


}


int main() {
	TestDeinitializationTurnsComparatorOffAndKeepsSharedBits();
	TestDeinitializedRefusesAndRestores();
	TestFailingBeforeHookChangesNothing();
	TestHooksRunInOrder();
	TestDestructorStopsInitializedComparator();
	TestDestructorLeavesNeverInitializedComparator();

	return VhalCheck::Finish("TestCompAdapter001");
}
