#include <VHAL.h>
#include <Stm32F4TimSim.h>
#include <Adapter/Port/STM32/F4/TIMAdapterF4.h>
#include <Adapter/Helper/TIM/ITIMHelper.h>
#include <Adapter/Helper/TIM/TIMOutputCompareHelper.h>
#include <VhalCheck.h>


// The timer helpers enter a critical section around their register writes. The host has no interrupt to guard against, so the
// section does nothing.
inline void System::CriticalSection(bool) { }


// The examples of the timer helper wiki pages (.wiki/Periphery/Adapter/Helper/TIM/ITIMHelper.md and TIMOutputCompareHelper.md).
// Each example below is the code of its page, with the adapter declared in it. This test compiles them on the F4 timer model
// (TIM2, an 84 MHz bus clock) and checks the values the page states.


namespace {


// ----- ITIMHelper.md: SetBaseFrequency -----

void ExampleSetBaseFrequency() {
	ATIM tim2(TIM2, 84000000u);
	ITIMHelper<float> helper(tim2, ATIM::Channel::C1);
	helper.SetBaseFrequency(1000.0f); // 1 kHz

	VHAL_CHECK_NEAR(84000000.0 / ((tim2.GetParameters().prescaler + 1.0) * (tim2.GetParameters().period + 1.0)), 1000.0, 0.5);
}


// ----- TIMOutputCompareHelper.md: PWM with frequency and duty -----

void ExamplePwmFrequencyAndDuty() {
	ATIM tim2(TIM2, 84000000u);
	TIMOutputCompareHelper<float> pwm(tim2, ATIM::Channel::C1);

	// Set 10 kHz, 25% duty
	pwm.SetFrequencyInfo({ .frequencyHz = 10000.0f, .duty = 25.0f });
	pwm.SetState(true);

	// Change duty at runtime
	pwm.SetDuty(50.0f);

	// Read back
	TIMOutputCompareHelper<float>::FrequencyInfo info = pwm.GetFrequencyInfo();
	VHAL_CHECK_NEAR(info.frequencyHz, 10000.0, 1.0);
	VHAL_CHECK_NEAR(info.duty, 50.0, 0.5);
}


// ----- TIMOutputCompareHelper.md: square wave -----

void ExampleSquareWave() {
	ATIM tim2(TIM2, 84000000u);
	TIMOutputCompareHelper<float> wave(tim2, ATIM::Channel::C2);
	tim2.SetPeriod(83999); // 84 MHz / 84000 ticks = 1 kHz at prescaler 0
	wave.TuneHalfCompare(1000); // 1 kHz square wave
	wave.SetState(true);

	TIMOutputCompareHelper<float>::FrequencyInfo info = wave.GetFrequencyInfo();
	VHAL_CHECK_NEAR(info.frequencyHz, 1000.0, 0.5);
	VHAL_CHECK_NEAR(info.duty, 50.0, 0.5);
}


// ----- TIMOutputCompareHelper.md: several settings in a row -----

void ExampleSeveralSettings() {
	ATIM tim2(TIM2, 84000000u);
	TIMOutputCompareHelper<float> pwm(tim2, ATIM::Channel::C1);
	pwm.SetFrequency(20000.0f);
	pwm.SetDuty(75.0f);
	pwm.SetState(true);
	pwm.EnableCounter(true);

	TIMOutputCompareHelper<float>::FrequencyInfo info = pwm.GetFrequencyInfo();
	VHAL_CHECK_NEAR(info.frequencyHz, 20000.0, 1.0);
	VHAL_CHECK_NEAR(info.duty, 75.0, 0.5);
}


}


int main() {
	ExampleSetBaseFrequency();
	ExamplePwmFrequencyAndDuty();
	ExampleSquareWave();
	ExampleSeveralSettings();

	return VhalCheck::Finish("TestTimHelperWikiExamples");
}
