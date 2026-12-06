#include <VHAL.h>
#include <Ens001Sim.h>
#include <VhalCheck.h>
#include <Adapter/Port/ENS/001/PGAAdapter001.h>

#include <vector>


namespace {


// PGA_CTRL: bits 1:0 enable, bits 6:4 gain, bits 10:8 positive input, bits 13:12 negative input.
constexpr uint32 EnableMask = 0x03u;


void ResetRegisters() {
	simAnac = {};
}


// Exposes the state the adapter keeps.
class PGAProbe : public PGAAdapter001 {
public:
	using PGAAdapter001::PGAAdapter001;

	PeripheryState State() const {
		return peripheryState;
	}
};


PGAAdapter001::Parameters ConfiguredParameters() {
	PGAAdapter001::Parameters parameters;
	parameters.negativeInput = PGAAdapter001::NegativeInput::VIN1;
	parameters.positiveInput = PGAAdapter001::PositiveInput::VIP1;
	parameters.gain = PGAAdapter001::Gain::X3_X4;
	parameters.output = PGAAdapter001::Output::ToADC;
	return parameters;
}


// Deinitialization clears the two enable bits and keeps the configured gain and inputs. The other analog blocks are left as they
// were.
void TestDeinitializationDisablesAmplifierAndKeepsConfiguration() {
	ResetRegisters();
	PGAProbe pga(&simAnac);
	pga.SetParameters(ConfiguredParameters());
	VHAL_CHECK(pga.State() == IAdapter::PeripheryState::initialized);
	VHAL_CHECK_EQ(simAnac.PGA_CTRL & EnableMask, 0);
	simAnac.PGA_CTRL |= EnableMask;
	uint32 configuration = simAnac.PGA_CTRL & ~EnableMask;
	simAnac.COMP0_CTRL = 1u << 0;
	simAnac.BOOST_CTRL = 0x12;

	VHAL_CHECK(pga.Deinitialization() == ResultStatus::ok);
	VHAL_CHECK_EQ(simAnac.PGA_CTRL & EnableMask, 0);
	VHAL_CHECK_EQ(simAnac.PGA_CTRL & ~EnableMask, configuration);
	VHAL_CHECK(pga.State() == IAdapter::PeripheryState::deinitialized);
	VHAL_CHECK_EQ(simAnac.COMP0_CTRL, 1u << 0);
	VHAL_CHECK_EQ(simAnac.BOOST_CTRL, 0x12u);
}


// A following SetParameters() configures the amplifier again and initializes the state.
void TestSetParametersAfterDeinitializationInitializesAgain() {
	ResetRegisters();
	PGAProbe pga(&simAnac);
	pga.SetParameters(ConfiguredParameters());
	VHAL_CHECK(pga.Deinitialization() == ResultStatus::ok);
	VHAL_CHECK(pga.State() == IAdapter::PeripheryState::deinitialized);

	pga.SetParameters(ConfiguredParameters());
	VHAL_CHECK(pga.State() == IAdapter::PeripheryState::initialized);
	VHAL_CHECK_EQ((simAnac.PGA_CTRL >> 4) & 0x07, 2);
}


// A before-hook that fails leaves the amplifier running: nothing is changed, and the state stays initialized.
void TestFailingBeforeHookChangesNothing() {
	ResetRegisters();
	PGAProbe pga(&simAnac);
	pga.SetParameters(ConfiguredParameters());
	simAnac.PGA_CTRL |= EnableMask;
	uint32 control = simAnac.PGA_CTRL;
	pga.beforePeripheryDeinitialization = []() -> ResultStatus {
		return ResultStatus::error;
	};

	VHAL_CHECK(pga.Deinitialization() == ResultStatus::error);
	VHAL_CHECK_EQ(simAnac.PGA_CTRL, control);
	VHAL_CHECK(pga.State() == IAdapter::PeripheryState::initialized);
}


// The before-hook runs while the amplifier is still enabled, and the after-hook runs once the port has turned it off.
void TestHooksRunInOrder() {
	ResetRegisters();
	PGAProbe pga(&simAnac);
	pga.SetParameters(ConfiguredParameters());
	simAnac.PGA_CTRL |= EnableMask;
	std::vector<int> order;
	uint32 enableInBeforeHook = 0;
	uint32 enableInAfterHook = 0xFF;
	pga.beforePeripheryDeinitialization = [&order, &enableInBeforeHook]() -> ResultStatus {
		order.push_back(1);
		enableInBeforeHook = simAnac.PGA_CTRL & EnableMask;
		return ResultStatus::ok;
	};
	pga.afterPeripheryDeinitialization = [&order, &enableInAfterHook]() -> ResultStatus {
		order.push_back(3);
		enableInAfterHook = simAnac.PGA_CTRL & EnableMask;
		return ResultStatus::ok;
	};

	VHAL_CHECK(pga.Deinitialization() == ResultStatus::ok);
	VHAL_CHECK_EQ(enableInBeforeHook, EnableMask);
	VHAL_CHECK_EQ(enableInAfterHook, 0);
	VHAL_CHECK(order == std::vector<int>({1, 3}));
}


// The destructor turns an initialized amplifier off.
void TestDestructorDisablesInitializedAmplifier() {
	ResetRegisters();
	{
		PGAAdapter001 pga(&simAnac);
		pga.SetParameters(ConfiguredParameters());
		simAnac.PGA_CTRL |= EnableMask;
	}

	VHAL_CHECK_EQ(simAnac.PGA_CTRL & EnableMask, 0);
}


// The destructor of an amplifier that was never initialized does not touch the block.
void TestDestructorLeavesNeverInitializedAmplifier() {
	ResetRegisters();
	{
		PGAAdapter001 pga(&simAnac);
		simAnac.PGA_CTRL = EnableMask;
	}

	VHAL_CHECK_EQ(simAnac.PGA_CTRL, EnableMask);
}


// A before-hook that fails inside SetParameters() means nothing was configured: the registers keep their value, the state stays
// notInitialized, and the destructor does not touch the block. A later SetParameters() that succeeds initializes the amplifier.
void TestFailingBeforeHookInSetParametersLeavesNotInitialized() {
	ResetRegisters();
	{
		PGAProbe pga(&simAnac);
		pga.beforePeripheryInitialization = []() -> ResultStatus {
			return ResultStatus::error;
		};
		simAnac.PGA_CTRL = EnableMask;
		pga.SetParameters(ConfiguredParameters());
		VHAL_CHECK(pga.State() == IAdapter::PeripheryState::notInitialized);
		VHAL_CHECK_EQ(simAnac.PGA_CTRL, EnableMask);

		pga.beforePeripheryInitialization = nullptr;
		pga.SetParameters(ConfiguredParameters());
		VHAL_CHECK(pga.State() == IAdapter::PeripheryState::initialized);
	}

	VHAL_CHECK_EQ(simAnac.PGA_CTRL & EnableMask, 0);
}


}


int main() {
	TestDeinitializationDisablesAmplifierAndKeepsConfiguration();
	TestSetParametersAfterDeinitializationInitializesAgain();
	TestFailingBeforeHookChangesNothing();
	TestHooksRunInOrder();
	TestDestructorDisablesInitializedAmplifier();
	TestDestructorLeavesNeverInitializedAmplifier();
	TestFailingBeforeHookInSetParametersLeavesNotInitialized();

	return VhalCheck::Finish("TestPgaAdapter001");
}
