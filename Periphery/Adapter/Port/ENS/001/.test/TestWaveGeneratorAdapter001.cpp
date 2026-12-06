#include <VHAL.h>
#include <Ens001Sim.h>
#include <VhalCheck.h>
#include <Adapter/Port/ENS/001/WaveGeneratorAdapter001.h>

#include <vector>


namespace {


constexpr uint32 DriverEnableBit = 1u << 0;
constexpr uint32 InterruptFlagsCleared = CMSDK_WAVE_GEN_DRV_INT_FIRSTADDR_CLR_Msk | CMSDK_WAVE_GEN_DRV_INT_SECONDADDR_CLR_Msk;


void ResetRegisters() {
	simWaveGen = {};
	simSyscon = {};
}


// Exposes the state the adapter keeps.
class WaveGenProbe : public WaveGeneratorAdapter001 {
public:
	using WaveGeneratorAdapter001::WaveGeneratorAdapter001;

	PeripheryState State() const {
		return peripheryState;
	}
};


WaveGeneratorAdapter001::Parameters ConfiguredParameters() {
	WaveGeneratorAdapter001::Parameters parameters;
	parameters.config = WaveGeneratorAdapter001::Config::RestEnable;
	parameters.restTime = 7;
	parameters.halfWavePeriod = 1000;
	return parameters;
}


// Deinitialization stops the driver and clears the interrupt enable. The configuration and the interrupt addresses are kept, and
// the pending flags are written back as cleared.
void TestDeinitializationStopsDriverAndDisablesInterrupt() {
	ResetRegisters();
	WaveGenProbe wave(WAVE_GEN_DRVA_BLK0);
	wave.SetParameters(ConfiguredParameters());
	VHAL_CHECK(wave.State() == IAdapter::PeripheryState::initialized);
	wave.Start();
	wave.SetInterruptAddresses(5, 9);
	wave.EnableInterrupt(true);
	uint32 configuration = simWaveGen.WAVE_GEN_DRV_CONFIG_REG;
	uint32 restTime = simWaveGen.WAVE_GEN_DRV_REST_T_REG;
	simWaveGen.WAVE_GEN_DRV_CTRL_REG |= 1u << 2;
	VHAL_CHECK_EQ(simWaveGen.WAVE_GEN_DRV_CTRL_REG & DriverEnableBit, DriverEnableBit);

	VHAL_CHECK(wave.Deinitialization() == ResultStatus::ok);
	VHAL_CHECK_EQ(simWaveGen.WAVE_GEN_DRV_CTRL_REG & DriverEnableBit, 0);
	VHAL_CHECK_EQ(simWaveGen.WAVE_GEN_DRV_CTRL_REG & (1u << 2), 1u << 2);
	VHAL_CHECK_EQ(simWaveGen.WAVE_GEN_DRV_INT_REG & CMSDK_WAVE_GEN_DRV_INT_EN_Msk, 0);
	VHAL_CHECK_EQ(simWaveGen.WAVE_GEN_DRV_INT_REG & CMSDK_WAVE_GEN_DRV_INT_FIRST_ADDR_Msk, 5u << CMSDK_WAVE_GEN_DRV_INT_FIRST_ADDR_Pos);
	VHAL_CHECK_EQ(simWaveGen.WAVE_GEN_DRV_INT_REG & InterruptFlagsCleared, InterruptFlagsCleared);
	VHAL_CHECK_EQ(simWaveGen.WAVE_GEN_DRV_CONFIG_REG, configuration);
	VHAL_CHECK_EQ(simWaveGen.WAVE_GEN_DRV_REST_T_REG, restTime);
	VHAL_CHECK(wave.State() == IAdapter::PeripheryState::deinitialized);
}


// A raised flag does not run the callback once the interrupt is off, because the enable in the shadow is cleared.
void TestDisabledInterruptDoesNotRunCallback() {
	ResetRegisters();
	WaveGenProbe wave(WAVE_GEN_DRVA_BLK0);
	wave.SetParameters(ConfiguredParameters());
	wave.EnableInterrupt(true);
	int callbackCount = 0;
	wave.onInterrupt = [&callbackCount](auto) {
		++callbackCount;
	};
	VHAL_CHECK(wave.Deinitialization() == ResultStatus::ok);

	simWaveGen.WAVE_GEN_DRV_INT_REG |= CMSDK_WAVE_GEN_DRV_INT_FIRSTADDR_STS_Msk;
	wave.IrqHandler();
	VHAL_CHECK_EQ(callbackCount, 0);
}


// A following SetParameters() initializes the state again, and the driver starts.
void TestSetParametersAfterDeinitializationStartsAgain() {
	ResetRegisters();
	WaveGenProbe wave(WAVE_GEN_DRVA_BLK0);
	wave.SetParameters(ConfiguredParameters());
	VHAL_CHECK(wave.Deinitialization() == ResultStatus::ok);
	VHAL_CHECK(wave.State() == IAdapter::PeripheryState::deinitialized);

	wave.SetParameters(ConfiguredParameters());
	VHAL_CHECK(wave.State() == IAdapter::PeripheryState::initialized);
	wave.Start();
	VHAL_CHECK_EQ(simWaveGen.WAVE_GEN_DRV_CTRL_REG & DriverEnableBit, DriverEnableBit);
}


// A before-hook that fails leaves the generator running: nothing is changed, and the state stays initialized.
void TestFailingBeforeHookChangesNothing() {
	ResetRegisters();
	WaveGenProbe wave(WAVE_GEN_DRVA_BLK0);
	wave.SetParameters(ConfiguredParameters());
	wave.Start();
	wave.EnableInterrupt(true);
	uint32 control = simWaveGen.WAVE_GEN_DRV_CTRL_REG;
	uint32 interrupt = simWaveGen.WAVE_GEN_DRV_INT_REG;
	wave.beforePeripheryDeinitialization = []() -> ResultStatus {
		return ResultStatus::error;
	};

	VHAL_CHECK(wave.Deinitialization() == ResultStatus::error);
	VHAL_CHECK_EQ(simWaveGen.WAVE_GEN_DRV_CTRL_REG, control);
	VHAL_CHECK_EQ(simWaveGen.WAVE_GEN_DRV_INT_REG, interrupt);
	VHAL_CHECK(wave.State() == IAdapter::PeripheryState::initialized);
}


// The before-hook runs while the driver is still running, and the after-hook runs once the port has stopped it.
void TestHooksRunInOrder() {
	ResetRegisters();
	WaveGenProbe wave(WAVE_GEN_DRVA_BLK0);
	wave.SetParameters(ConfiguredParameters());
	wave.Start();
	std::vector<int> order;
	uint32 runningInBeforeHook = 0;
	uint32 runningInAfterHook = 0xFF;
	wave.beforePeripheryDeinitialization = [&order, &runningInBeforeHook]() -> ResultStatus {
		order.push_back(1);
		runningInBeforeHook = simWaveGen.WAVE_GEN_DRV_CTRL_REG & DriverEnableBit;
		return ResultStatus::ok;
	};
	wave.afterPeripheryDeinitialization = [&order, &runningInAfterHook]() -> ResultStatus {
		order.push_back(3);
		runningInAfterHook = simWaveGen.WAVE_GEN_DRV_CTRL_REG & DriverEnableBit;
		return ResultStatus::ok;
	};

	VHAL_CHECK(wave.Deinitialization() == ResultStatus::ok);
	VHAL_CHECK_EQ(runningInBeforeHook, DriverEnableBit);
	VHAL_CHECK_EQ(runningInAfterHook, 0);
	VHAL_CHECK(order == std::vector<int>({1, 3}));
}


// The destructor turns an initialized generator off.
void TestDestructorStopsInitializedGenerator() {
	ResetRegisters();
	{
		WaveGeneratorAdapter001 wave(WAVE_GEN_DRVA_BLK0);
		wave.SetParameters(ConfiguredParameters());
		wave.Start();
		wave.EnableInterrupt(true);
	}

	VHAL_CHECK_EQ(simWaveGen.WAVE_GEN_DRV_CTRL_REG & DriverEnableBit, 0);
	VHAL_CHECK_EQ(simWaveGen.WAVE_GEN_DRV_INT_REG & CMSDK_WAVE_GEN_DRV_INT_EN_Msk, 0);
}


// The destructor of a generator that was never initialized does not touch the block.
void TestDestructorLeavesNeverInitializedGenerator() {
	ResetRegisters();
	{
		WaveGeneratorAdapter001 wave(WAVE_GEN_DRVA_BLK0);
		simWaveGen.WAVE_GEN_DRV_CTRL_REG = DriverEnableBit;
	}

	VHAL_CHECK_EQ(simWaveGen.WAVE_GEN_DRV_CTRL_REG, DriverEnableBit);
}


// A before-hook that fails inside SetParameters() means nothing was configured: the registers keep their value, the state stays
// notInitialized, and the destructor does not touch the block. A later SetParameters() that succeeds initializes the generator.
void TestFailingBeforeHookInSetParametersLeavesNotInitialized() {
	ResetRegisters();
	{
		WaveGenProbe wave(WAVE_GEN_DRVA_BLK0);
		wave.beforePeripheryInitialization = []() -> ResultStatus {
			return ResultStatus::error;
		};
		simWaveGen.WAVE_GEN_DRV_CTRL_REG = DriverEnableBit;
		wave.SetParameters(ConfiguredParameters());
		VHAL_CHECK(wave.State() == IAdapter::PeripheryState::notInitialized);
		VHAL_CHECK_EQ(simWaveGen.WAVE_GEN_DRV_CTRL_REG, DriverEnableBit);

		wave.beforePeripheryInitialization = nullptr;
		wave.SetParameters(ConfiguredParameters());
		VHAL_CHECK(wave.State() == IAdapter::PeripheryState::initialized);
	}

	VHAL_CHECK_EQ(simWaveGen.WAVE_GEN_DRV_CTRL_REG & DriverEnableBit, 0);
}


}


int main() {
	TestDeinitializationStopsDriverAndDisablesInterrupt();
	TestDisabledInterruptDoesNotRunCallback();
	TestSetParametersAfterDeinitializationStartsAgain();
	TestFailingBeforeHookChangesNothing();
	TestHooksRunInOrder();
	TestDestructorStopsInitializedGenerator();
	TestDestructorLeavesNeverInitializedGenerator();
	TestFailingBeforeHookInSetParametersLeavesNotInitialized();

	return VhalCheck::Finish("TestWaveGeneratorAdapter001");
}
