// Size probe of the F1 timer adapter: one translation unit for the Cortex-M3 of the F103 medium density part, with the CMSIS
// headers of the part. The probe calls the members of the adapter, so the code of the port is in the object. The size tool
// prints its text and its data and bss, which is the RAM the adapter takes.
#include <VHALConfig.h>
#include <Adapter/Port/STM32/Platform.h>
#include <Adapter/Port/STM32/F1/TimAdapterF1.h>


namespace {


TimAdapterF1 advancedTimer(TIM1, 72000000U);
TimAdapterF1 generalTimer(TIM2, 72000000U);


}


ResultStatus SizeTimF1Probe() {
	TimAdapterF1::Parameters parameters;
	parameters.prescaler = 71;
	parameters.period = 999;
	parameters.repetitionCounter = 3;
	ResultStatus status = advancedTimer.SetParameters(parameters);

	TimAdapterF1::OutputCompareParameters compare;
	compare.channel = TimAdapterF1::Channel::C1;
	compare.mode = TimAdapterF1::OutputCompare::Pwm;
	status = advancedTimer.ConfigOutputCompareParameters({ compare });

	TimAdapterF1::InputCaptureParameters capture;
	capture.channel = TimAdapterF1::Channel::C2;
	capture.prescaler = TimAdapterF1::InputPrescaler::Div1;
	capture.filter = TimAdapterF1::InputFilterOption(LL_TIM_IC_FILTER_FDIV1);
	capture.remapping = TimAdapterF1::InputRemappingOption(0);
	capture.polarity = TimAdapterF1::InputPolarity::Falling;
	capture.selection = TimAdapterF1::InputSelection::Direct;
	status = generalTimer.ConfigInputCaptureParameters({ capture });

	advancedTimer.SetDivision(TimAdapterF1::ClockDivision::D2);
	advancedTimer.SetPeriod(1000);
	advancedTimer.SetCompare(TimAdapterF1::Channel::C1, 500);
	advancedTimer.SetCompareMode(TimAdapterF1::Channel::C1, TimAdapterF1::OutputCompare::Toggle);
	advancedTimer.SetChannelsState({ { TimAdapterF1::Channel::C1, TimAdapterF1::ChannelEnableSelect::EnableAll } });
	advancedTimer.EnableCounter(true);
	advancedTimer.GenerateUpdateEvent();
	static_cast<void>(generalTimer.GetCapture(TimAdapterF1::Channel::C2));
	status = advancedTimer.EnableInterrupt({ TimAdapterF1::Interrupt::Break, TimAdapterF1::Interrupt::CaptureCompare1 });
	status = advancedTimer.DisableInterrupt({ TimAdapterF1::Interrupt::Break });
	advancedTimer.IrqHandler();

	return status;
}
