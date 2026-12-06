// Size probe of the F1 timer adapter: one translation unit for the Cortex-M3 of the F103 medium density part, with the CMSIS
// headers of the part. The probe calls the members of the adapter, so the code of the port is in the object. The size tool
// prints its text and its data and bss, which is the RAM the adapter takes.
#include <VHALConfig.h>
#include <Adapter/Port/STM32/Platform.h>
#include <Adapter/Port/STM32/F1/TIMAdapterF1.h>


namespace {


TIMAdapterF1 advancedTimer(TIM1, 72000000U);
TIMAdapterF1 generalTimer(TIM2, 72000000U);


}


ResultStatus SizeTimF1Probe() {
	TIMAdapterF1::Parameters parameters;
	parameters.prescaler = 71;
	parameters.period = 999;
	parameters.repetitionCounter = 3;
	ResultStatus status = advancedTimer.SetParameters(parameters);

	TIMAdapterF1::OutputCompareParameters compare;
	compare.channel = TIMAdapterF1::Channel::C1;
	compare.mode = TIMAdapterF1::OutputCompare::Pwm;
	status = advancedTimer.ConfigOutputCompareParameters({ compare });

	TIMAdapterF1::InputCaptureParameters capture;
	capture.channel = TIMAdapterF1::Channel::C2;
	capture.prescaler = TIMAdapterF1::InputPrescaler::Div1;
	capture.filter = TIMAdapterF1::InputFilterOption(LL_TIM_IC_FILTER_FDIV1);
	capture.remapping = TIMAdapterF1::InputRemappingOption(0);
	capture.polarity = TIMAdapterF1::InputPolarity::RisingFalling;
	capture.selection = TIMAdapterF1::InputSelection::Direct;
	status = generalTimer.ConfigInputCaptureParameters({ capture });

	advancedTimer.SetDivision(TIMAdapterF1::ClockDivision::D2);
	advancedTimer.SetPeriod(1000);
	advancedTimer.SetCompare(TIMAdapterF1::Channel::C1, 500);
	advancedTimer.SetCompareMode(TIMAdapterF1::Channel::C1, TIMAdapterF1::OutputCompare::Toggle);
	advancedTimer.SetChannelsState({ { TIMAdapterF1::Channel::C1, TIMAdapterF1::ChannelEnableSelect::EnableAll } });
	advancedTimer.EnableCounter(true);
	advancedTimer.GenerateUpdateEvent();
	static_cast<void>(generalTimer.GetCapture(TIMAdapterF1::Channel::C2));
	status = advancedTimer.EnableInterrupt({ TIMAdapterF1::Interrupt::Break, TIMAdapterF1::Interrupt::CaptureCompare1 });
	status = advancedTimer.DisableInterrupt({ TIMAdapterF1::Interrupt::Break });
	advancedTimer.IrqHandler();

	return status;
}
