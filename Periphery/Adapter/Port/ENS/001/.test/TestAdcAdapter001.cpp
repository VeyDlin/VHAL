#include <VHAL.h>
#include <Ens001Sim.h>
#include <VhalCheck.h>
#include <Adapter/Port/ENS/001/ADCAdapter001.h>


namespace {


void ResetRegisters() {
	simAdc = {};
	simSyscon = {};
}


// Exposes SetRegularChannel, which the group configuration calls with ranks 1 and up.
class ADCProbe : public ADCAdapter001 {
public:
	using ADCAdapter001::ADCAdapter001;
	using ADCAdapter001::SetRegularChannel;
};


// A group of one channel in rank 1 starts with ok, and its sampling time is written to the register. 5 ns maps to the longest
// sampling time, 3 (five clocks).
void TestSingleChannelGroupConfigures() {
	ResetRegisters();
	ADCAdapter001 adc(&simAdc, 0);

	VHAL_CHECK(adc.ConfigRegularGroup({}, { { 3, 5 } }) == ResultStatus::ok);
	VHAL_CHECK_EQ(simAdc.ADC_SAMP_TIME, 3);
}


// Runs one read with the end-of-conversion flag set by the test, and returns the channel register that the read selected.
uint32 ReadSelectedChannel(ADCProbe &adc) {
	simAdc.ADC_SR = 1; // EOC_FLAG
	simAdc.ADC_DATA = 0;
	adc.Read<uint16>();
	return simAdc.ADC_CH_SEL;
}


// The converter has one regular rank, rank 1: a channel in that rank is selected and its sampling time is written.
void TestRankOneSelectsChannel() {
	ResetRegisters();
	ADCProbe adc(&simAdc, 0);

	Result<uint32> result = adc.SetRegularChannel({ 3, 5 }, 1);
	VHAL_CHECK(result.IsOk());
	VHAL_CHECK_EQ(simAdc.ADC_SAMP_TIME, 3);
	VHAL_CHECK_EQ(ReadSelectedChannel(adc), 3);
}


// The converter has no rank 2. A channel in rank 2 is refused with a status: it is not selected, so a read still selects the
// default channel 0, and its sampling time is not written.
void TestRankTwoIsRefused() {
	ResetRegisters();
	ADCProbe adc(&simAdc, 0);

	Result<uint32> result = adc.SetRegularChannel({ 3, 5 }, 2);
	VHAL_CHECK(result.IsErr());
	VHAL_CHECK(result.IsErr() && result.Error() == ResultStatus::notSupported);
	VHAL_CHECK_EQ(simAdc.ADC_SAMP_TIME, 0);
	VHAL_CHECK_EQ(ReadSelectedChannel(adc), 0);
}


// Deinitialization stops the converter: the enable and start bits and the interrupt enables are cleared. The clock gate of the
// block stays on, because the BSP owns the clock.
void TestDeinitializationTurnsConverterOff() {
	ResetRegisters();
	ADCAdapter001 adc(&simAdc, 0);
	VHAL_CHECK(adc.SetParameters({}) == ResultStatus::ok);
	simAdc.ADC_CTRL = (1 << 0) | (1 << 8); // ADC_EN and ADC_START
	simAdc.ADC_IER = 3;
	simSyscon.APB_CLKEN = (1 << 13);

	VHAL_CHECK(adc.Deinitialization() == ResultStatus::ok);
	VHAL_CHECK_EQ(simAdc.ADC_CTRL & ((1 << 0) | (1 << 8)), 0);
	VHAL_CHECK_EQ(simAdc.ADC_IER, 0);
	VHAL_CHECK_EQ(simSyscon.APB_CLKEN & (1 << 13), 1 << 13);
}


// After Deinitialization every operation that returns a status refuses with noInit, and a following SetParameters works again.
void TestDeinitializedRefusesAndRestores() {
	ResetRegisters();
	ADCAdapter001 adc(&simAdc, 0);
	VHAL_CHECK(adc.SetParameters({}) == ResultStatus::ok);
	VHAL_CHECK(adc.Deinitialization() == ResultStatus::ok);

	VHAL_CHECK(adc.Calibration() == ResultStatus::noInit);
	VHAL_CHECK(adc.ConfigRegularGroup({}, { { 3, 5 } }) == ResultStatus::noInit);
	simAdc.ADC_SR = 1; // EOC_FLAG, so that a converter which still runs does not poll until its timeout
	Result<uint16> read = adc.Read<uint16>();
	VHAL_CHECK(read.IsErr() && read.Error() == ResultStatus::noInit);

	VHAL_CHECK(adc.SetParameters({}) == ResultStatus::ok);
	VHAL_CHECK(adc.Calibration() == ResultStatus::ok);
	VHAL_CHECK(adc.ConfigRegularGroup({}, { { 3, 5 } }) == ResultStatus::ok);
}


// A before-hook that refuses stops Deinitialization with its status and changes nothing: the converter stays on and the state
// stays initialized.
void TestFailingBeforeHookChangesNothing() {
	ResetRegisters();
	ADCAdapter001 adc(&simAdc, 0);
	VHAL_CHECK(adc.SetParameters({}) == ResultStatus::ok);
	simAdc.ADC_CTRL = (1 << 0);
	adc.beforePeripheryDeinitialization = []() -> ResultStatus { return ResultStatus::busy; };

	VHAL_CHECK(adc.Deinitialization() == ResultStatus::busy);
	VHAL_CHECK_EQ(simAdc.ADC_CTRL & (1 << 0), 1 << 0);
	VHAL_CHECK(adc.Calibration() == ResultStatus::ok);
}


// The hooks run in order: the before-hook, then the port's part (the converter is already off when the after-hook runs), then the
// after-hook.
void TestHooksRunInOrder() {
	ResetRegisters();
	ADCAdapter001 adc(&simAdc, 0);
	VHAL_CHECK(adc.SetParameters({}) == ResultStatus::ok);
	simAdc.ADC_CTRL = (1 << 0);
	// The hooks write into one trail, which the lambdas capture by reference: a Callback::Function holds two pointers' worth of state.
	struct HookTrail {
		int step = 0;
		int beforeStep = 0;
		int afterStep = 0;
		uint32 controlAtAfter = 1;
	};
	HookTrail trail;
	int& beforeStep = trail.beforeStep;
	int& afterStep = trail.afterStep;
	uint32& controlAtAfter = trail.controlAtAfter;
	adc.beforePeripheryDeinitialization = [&trail]() -> ResultStatus { trail.beforeStep = ++trail.step; return ResultStatus::ok; };
	adc.afterPeripheryDeinitialization = [&trail]() -> ResultStatus {
		trail.afterStep = ++trail.step;
		trail.controlAtAfter = simAdc.ADC_CTRL & (1 << 0);
		return ResultStatus::ok;
	};

	VHAL_CHECK(adc.Deinitialization() == ResultStatus::ok);
	VHAL_CHECK_EQ(beforeStep, 1);
	VHAL_CHECK_EQ(afterStep, 2);
	VHAL_CHECK_EQ(controlAtAfter, 0);
}


// An initialized adapter turns the converter off when it is destroyed.
void TestDestructorTurnsInitializedConverterOff() {
	ResetRegisters();
	{
		ADCAdapter001 adc(&simAdc, 0);
		VHAL_CHECK(adc.SetParameters({}) == ResultStatus::ok);
		simAdc.ADC_CTRL = (1 << 0);
	}

	VHAL_CHECK_EQ(simAdc.ADC_CTRL & (1 << 0), 0);
}


// An adapter that was never initialized leaves the converter as it finds it when it is destroyed.
void TestDestructorLeavesNeverInitializedConverter() {
	ResetRegisters();
	{
		ADCAdapter001 adc(&simAdc, 0);
		simAdc.ADC_CTRL = (1 << 0);
	}

	VHAL_CHECK_EQ(simAdc.ADC_CTRL & (1 << 0), 1 << 0);
}


}


int main() {
	TestSingleChannelGroupConfigures();
	TestRankOneSelectsChannel();
	TestRankTwoIsRefused();
	TestDeinitializationTurnsConverterOff();
	TestDeinitializedRefusesAndRestores();
	TestFailingBeforeHookChangesNothing();
	TestHooksRunInOrder();
	TestDestructorTurnsInitializedConverterOff();
	TestDestructorLeavesNeverInitializedConverter();

	return VhalCheck::Finish("TestAdcAdapter001");
}
