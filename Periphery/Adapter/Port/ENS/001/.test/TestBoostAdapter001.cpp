#include <VHAL.h>
#include <Ens001Sim.h>
#include <VhalCheck.h>
#include <Adapter/Port/ENS/001/BoostAdapter001.h>

#include <vector>


namespace {


// BOOST_CTRL: bit 0 enable, bit 1 standby, bit 2 external mode, and the voltage bits above them.
constexpr uint32 EnableBit = 1u << 0;
constexpr uint32 StandbyBit = 1u << 1;
constexpr uint32 PmuBufferBit = 1u << 4;


void ResetRegisters() {
	simAnac = {};
	simSyscon = {};
}


// Exposes the state the adapter keeps.
class BoostProbe : public BoostAdapter001 {
public:
	using BoostAdapter001::BoostAdapter001;

	PeripheryState State() const {
		return peripheryState;
	}
};


BoostAdapter001::Parameters VoltageParameters() {
	BoostAdapter001::Parameters parameters;
	parameters.voltage = BoostAdapter001::VoltageSelect::V26;
	return parameters;
}


// Deinitialization clears the enable bit. The standby bit, the voltage bits, the PMU register and the shared analog clock are left
// as they were, and so is the other analog block.
void TestDeinitializationDisablesConverterAndKeepsSettings() {
	ResetRegisters();
	BoostProbe boost(&simAnac);
	VHAL_CHECK(boost.SetParameters(VoltageParameters()) == ResultStatus::ok);
	VHAL_CHECK(boost.State() == IAdapter::PeripheryState::initialized);
	boost.Enable();
	boost.Standby(true);
	simAnac.PMU_CTRL = PmuBufferBit | (1u << 2);
	simAnac.COMP0_CTRL = 1u << 0;
	uint32 voltageBits = simAnac.BOOST_CTRL & ~(EnableBit | StandbyBit);
	uint32 clockGate = simSyscon.APB_CLKEN;
	VHAL_CHECK(boost.IsEnabled());

	VHAL_CHECK(boost.Deinitialization() == ResultStatus::ok);
	VHAL_CHECK(!boost.IsEnabled());
	VHAL_CHECK_EQ(simAnac.BOOST_CTRL & EnableBit, 0);
	VHAL_CHECK_EQ(simAnac.BOOST_CTRL & StandbyBit, StandbyBit);
	VHAL_CHECK_EQ(simAnac.BOOST_CTRL & ~(EnableBit | StandbyBit), voltageBits);
	VHAL_CHECK_EQ(simAnac.PMU_CTRL, PmuBufferBit | (1u << 2));
	VHAL_CHECK_EQ(simAnac.COMP0_CTRL, 1u << 0);
	VHAL_CHECK_EQ(simSyscon.APB_CLKEN, clockGate);
	VHAL_CHECK(boost.State() == IAdapter::PeripheryState::deinitialized);
}


// A following SetParameters() configures the converter again, and Enable() starts it.
void TestSetParametersAfterDeinitializationStartsAgain() {
	ResetRegisters();
	BoostProbe boost(&simAnac);
	VHAL_CHECK(boost.SetParameters(VoltageParameters()) == ResultStatus::ok);
	VHAL_CHECK(boost.Deinitialization() == ResultStatus::ok);
	VHAL_CHECK(boost.State() == IAdapter::PeripheryState::deinitialized);

	VHAL_CHECK(boost.SetParameters(VoltageParameters()) == ResultStatus::ok);
	VHAL_CHECK(boost.State() == IAdapter::PeripheryState::initialized);
	boost.Enable();
	VHAL_CHECK(boost.IsEnabled());
}


// A before-hook that fails leaves the converter running: nothing is changed, and the state stays initialized.
void TestFailingBeforeHookChangesNothing() {
	ResetRegisters();
	BoostProbe boost(&simAnac);
	VHAL_CHECK(boost.SetParameters(VoltageParameters()) == ResultStatus::ok);
	boost.Enable();
	uint32 control = simAnac.BOOST_CTRL;
	boost.beforePeripheryDeinitialization = []() -> ResultStatus {
		return ResultStatus::error;
	};

	VHAL_CHECK(boost.Deinitialization() == ResultStatus::error);
	VHAL_CHECK_EQ(simAnac.BOOST_CTRL, control);
	VHAL_CHECK(boost.State() == IAdapter::PeripheryState::initialized);
}


// The before-hook runs while the converter is still enabled, and the after-hook runs once it is off.
void TestHooksRunInOrder() {
	ResetRegisters();
	BoostProbe boost(&simAnac);
	VHAL_CHECK(boost.SetParameters(VoltageParameters()) == ResultStatus::ok);
	boost.Enable();
	std::vector<int> order;
	uint32 enableInBeforeHook = 0;
	uint32 enableInAfterHook = 0xFF;
	boost.beforePeripheryDeinitialization = [&order, &enableInBeforeHook]() -> ResultStatus {
		order.push_back(1);
		enableInBeforeHook = simAnac.BOOST_CTRL & EnableBit;
		return ResultStatus::ok;
	};
	boost.afterPeripheryDeinitialization = [&order, &enableInAfterHook]() -> ResultStatus {
		order.push_back(3);
		enableInAfterHook = simAnac.BOOST_CTRL & EnableBit;
		return ResultStatus::ok;
	};

	VHAL_CHECK(boost.Deinitialization() == ResultStatus::ok);
	VHAL_CHECK_EQ(enableInBeforeHook, EnableBit);
	VHAL_CHECK_EQ(enableInAfterHook, 0);
	VHAL_CHECK(order == std::vector<int>({1, 3}));
}


// The destructor turns an initialized converter off.
void TestDestructorDisablesInitializedConverter() {
	ResetRegisters();
	{
		BoostAdapter001 boost(&simAnac);
		VHAL_CHECK(boost.SetParameters(VoltageParameters()) == ResultStatus::ok);
		boost.Enable();
	}

	VHAL_CHECK_EQ(simAnac.BOOST_CTRL & EnableBit, 0);
}


// The destructor of a converter that was never initialized does not touch the block.
void TestDestructorLeavesNeverInitializedConverter() {
	ResetRegisters();
	{
		BoostAdapter001 boost(&simAnac);
		simAnac.BOOST_CTRL = EnableBit;
	}

	VHAL_CHECK_EQ(simAnac.BOOST_CTRL, EnableBit);
}


}


int main() {
	TestDeinitializationDisablesConverterAndKeepsSettings();
	TestSetParametersAfterDeinitializationStartsAgain();
	TestFailingBeforeHookChangesNothing();
	TestHooksRunInOrder();
	TestDestructorDisablesInitializedConverter();
	TestDestructorLeavesNeverInitializedConverter();

	return VhalCheck::Finish("TestBoostAdapter001");
}
