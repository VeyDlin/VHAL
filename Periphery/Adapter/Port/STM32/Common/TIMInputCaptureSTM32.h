#pragma once
#include <Adapter/TIMAdapter.h>
#include <type_traits>


// Input capture set-up shared by the STM32 timer ports that use the LL functions of the same names (F4 and G0). It writes the
// active input, prescaler, filter and polarity of one channel. The remapping is left to the caller, because a port decides
// when a remapping of zero is written. The option types are read from the parameter type, so one set of casts serves every
// port that has the same enum values.
struct TIMInputCaptureSTM32 {
	// The input select: direct, indirect or TRC, in the CCMR1 or CCMR2 byte of the channel.
	template<typename Parameters>
	static constexpr uint32 CastInputSelection(const Parameters& channel) {
		using Selection = std::remove_cvref_t<decltype(channel.selection)>;
		switch (channel.selection) {
			case Selection::Direct:   return LL_TIM_ACTIVEINPUT_DIRECTTI;
			case Selection::Indirect: return LL_TIM_ACTIVEINPUT_INDIRECTTI;
			case Selection::TRC:      return LL_TIM_ACTIVEINPUT_TRC;
		}
		SystemAbort();
		return 0;
	}


	// The CC1P and CC1NP pair that selects the edge. Both edges is the pair 1 and 1 (RM0090 and RM0444, the CCxP and CCxNP
	// description of TIMx_CCER).
	template<typename Parameters>
	static constexpr uint32 CastInputPolarity(const Parameters& channel) {
		using Polarity = std::remove_cvref_t<decltype(channel.polarity)>;
		switch (channel.polarity) {
			case Polarity::Rising:        return LL_TIM_IC_POLARITY_RISING;
			case Polarity::Falling:       return LL_TIM_IC_POLARITY_FALLING;
			case Polarity::RisingFalling: return LL_TIM_IC_POLARITY_BOTHEDGE;
		}
		SystemAbort();
		return 0;
	}


	// Writes the active input, prescaler, filter and polarity of the channel. The values are LL values, as the port's header
	// defines them.
	template<typename HandleType, typename Parameters>
	static void Apply(HandleType *timHandle, const Parameters& channel) {
		LL_TIM_IC_SetActiveInput(timHandle, channel.channel.template Get<1>(), CastInputSelection(channel));
		LL_TIM_IC_SetPrescaler(timHandle, channel.channel.template Get<1>(), channel.prescaler.Get());
		LL_TIM_IC_SetFilter(timHandle, channel.channel.template Get<1>(), channel.filter.Get());
		LL_TIM_IC_SetPolarity(timHandle, channel.channel.template Get<1>(), CastInputPolarity(channel));
	}
};
