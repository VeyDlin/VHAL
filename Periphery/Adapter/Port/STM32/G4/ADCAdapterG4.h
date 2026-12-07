#pragma once
#include <Adapter/ADCAdapter.h>
#include <Utilities/Time/Ticks.h>
#if defined(VHAL_STM32_G4_DMA)
	#include "DMAAdapterG4.h"
#endif
#include <cstdint>
#include <span>


using AADC = class ADCAdapterG4;


#if defined(VHAL_STM32_G4_DMA)
class ADCAdapterG4: public ADCAdapter<ADC_TypeDef, ADMA> {
#else
class ADCAdapterG4: public ADCAdapter<ADC_TypeDef> {
#endif
protected:
	constexpr static uint32 stabilizationTime = 3;
	constexpr static uint32 allChannelsMask = 0x7FFFF;
	constexpr static uint8 watchdogOneCompareBits = 12;
	constexpr static uint8 watchdogTwoThreeCompareBits = 8;
	constexpr static uint32 watchdogOneThresholdMask = 0x0FFF0FFFU;
	constexpr static uint32 watchdogTwoThreeThresholdMask = 0x00FF00FFU;
	constexpr static uint32 watchdogOneConfigurationMask = ADC_CFGR_AWD1EN | ADC_CFGR_AWD1SGL | ADC_CFGR_AWD1CH_Msk;
	constexpr static uint32 watchdogInterruptMask = ADC_IER_AWD1IE | ADC_IER_AWD2IE | ADC_IER_AWD3IE;

	uint8 injectedChannels[4] = { 0, 0, 0, 0 };
	uint8 injectedLength = 0;
	uint8 regularRankLength = 1;

private:
	// Clears the enable of one watchdog, its channel selection, its interrupt and its flag. The restricted bits go in one stop window,
	// which is opened only when one of them changes (BeginRestrictedWindow). A refused window returns its status and writes nothing.
	ResultStatus DisableWatchdogUnit(uint8 number) {
		bool restrictedChanges = false;
		if (number == 1) {
			restrictedChanges = BitsDiffer(adcHandle->CFGR, ADC_CFGR_AWD1EN, 0U) || BitsDiffer(adcHandle->IER, ADC_IER_AWD1IE, 0U);
		} else if (number == 2) {
			restrictedChanges = BitsDiffer(adcHandle->AWD2CR, allChannelsMask, 0U) || BitsDiffer(adcHandle->IER, ADC_IER_AWD2IE, 0U);
		} else {
			restrictedChanges = BitsDiffer(adcHandle->AWD3CR, allChannelsMask, 0U) || BitsDiffer(adcHandle->IER, ADC_IER_AWD3IE, 0U);
		}

		StoppedGroups stopped;
		ResultStatus windowStatus = BeginRestrictedWindow(restrictedChanges, stopped);
		if (windowStatus != ResultStatus::ok) {
			return windowStatus;
		}

		if (number == 1) {
			WriteRegisterBits(adcHandle->CFGR, ADC_CFGR_AWD1EN, 0U);
			WriteRegisterBits(adcHandle->IER, ADC_IER_AWD1IE, 0U);
			LL_ADC_ClearFlag_AWD1(adcHandle);
		} else if (number == 2) {
			WriteRegisterBits(adcHandle->AWD2CR, allChannelsMask, 0U);
			WriteRegisterBits(adcHandle->IER, ADC_IER_AWD2IE, 0U);
			LL_ADC_ClearFlag_AWD2(adcHandle);
		} else {
			WriteRegisterBits(adcHandle->AWD3CR, allChannelsMask, 0U);
			WriteRegisterBits(adcHandle->IER, ADC_IER_AWD3IE, 0U);
			LL_ADC_ClearFlag_AWD3(adcHandle);
		}

		RestartStoppedGroups(stopped);
		return ResultStatus::ok;
	}



	// Starts the group and clears its end flag. Both sources set JADSTART (RM0440 section 21.4.15); an external source has its edge set first.
	ResultStatus ArmInjected() {
		if (!LL_ADC_IsEnabled(adcHandle)) {
			LL_ADC_Enable(adcHandle);
			System::DelayUs(stabilizationTime);
		}

		if (!LL_ADC_IsEnabled(adcHandle)) {
			return ResultStatus::notAvailable;
		}

		LL_ADC_ClearFlag_JEOS(adcHandle);

		// JADSTART is set for both sources. RM0440 section 21.4.15: an injected hardware trigger is ignored while JADSTART = 0.
		// For an external source the edge is set first, so the armed trigger starts the group on its event.
		if (injectedParameters.triggerSource.Get() != LL_ADC_INJ_TRIG_SOFTWARE) {
			LL_ADC_INJ_SetTriggerEdge(adcHandle, LL_ADC_INJ_TRIG_EXT_RISING);
		}
		LL_ADC_INJ_StartConversion(adcHandle);

		return ResultStatus::ok;
	}



	static constexpr uint32 injectedLengthArray[] = {
		LL_ADC_INJ_SEQ_SCAN_DISABLE,
		LL_ADC_INJ_SEQ_SCAN_ENABLE_2RANKS,
		LL_ADC_INJ_SEQ_SCAN_ENABLE_3RANKS,
		LL_ADC_INJ_SEQ_SCAN_ENABLE_4RANKS,
	};

	static constexpr uint32 injectedRankArray[] = {
		LL_ADC_INJ_RANK_1, LL_ADC_INJ_RANK_2, LL_ADC_INJ_RANK_3, LL_ADC_INJ_RANK_4
	};



	static constexpr uint32 sequencerLengthArray[] = {
		LL_ADC_REG_SEQ_SCAN_DISABLE,
		LL_ADC_REG_SEQ_SCAN_ENABLE_2RANKS,  LL_ADC_REG_SEQ_SCAN_ENABLE_3RANKS,
		LL_ADC_REG_SEQ_SCAN_ENABLE_4RANKS,  LL_ADC_REG_SEQ_SCAN_ENABLE_5RANKS,
		LL_ADC_REG_SEQ_SCAN_ENABLE_6RANKS,  LL_ADC_REG_SEQ_SCAN_ENABLE_7RANKS,
		LL_ADC_REG_SEQ_SCAN_ENABLE_8RANKS,  LL_ADC_REG_SEQ_SCAN_ENABLE_9RANKS,
		LL_ADC_REG_SEQ_SCAN_ENABLE_10RANKS, LL_ADC_REG_SEQ_SCAN_ENABLE_11RANKS,
		LL_ADC_REG_SEQ_SCAN_ENABLE_12RANKS, LL_ADC_REG_SEQ_SCAN_ENABLE_13RANKS,
		LL_ADC_REG_SEQ_SCAN_ENABLE_14RANKS, LL_ADC_REG_SEQ_SCAN_ENABLE_15RANKS,
		LL_ADC_REG_SEQ_SCAN_ENABLE_16RANKS,
	};

	static constexpr uint32 rankArray[] = {
		LL_ADC_REG_RANK_1,  LL_ADC_REG_RANK_2,  LL_ADC_REG_RANK_3,  LL_ADC_REG_RANK_4,
		LL_ADC_REG_RANK_5,  LL_ADC_REG_RANK_6,  LL_ADC_REG_RANK_7,  LL_ADC_REG_RANK_8,
		LL_ADC_REG_RANK_9,  LL_ADC_REG_RANK_10, LL_ADC_REG_RANK_11, LL_ADC_REG_RANK_12,
		LL_ADC_REG_RANK_13, LL_ADC_REG_RANK_14, LL_ADC_REG_RANK_15, LL_ADC_REG_RANK_16
	};

	static constexpr uint32 channelArray[] = {
		LL_ADC_CHANNEL_0, LL_ADC_CHANNEL_1,  LL_ADC_CHANNEL_2,  LL_ADC_CHANNEL_3,
		LL_ADC_CHANNEL_4, LL_ADC_CHANNEL_5,  LL_ADC_CHANNEL_6,  LL_ADC_CHANNEL_7,
		LL_ADC_CHANNEL_8, LL_ADC_CHANNEL_9,  LL_ADC_CHANNEL_10, LL_ADC_CHANNEL_11,
		LL_ADC_CHANNEL_12, LL_ADC_CHANNEL_13, LL_ADC_CHANNEL_14, LL_ADC_CHANNEL_15,
		LL_ADC_CHANNEL_16, LL_ADC_CHANNEL_17, LL_ADC_CHANNEL_18
	};


public:
	struct TriggerSource {
		static inline constexpr TriggerSourceOption Software        { LL_ADC_REG_TRIG_SOFTWARE };
		static inline constexpr TriggerSourceOption Timer1Trigger   { LL_ADC_REG_TRIG_EXT_TIM1_TRGO };
		static inline constexpr TriggerSourceOption Timer1Trigger2  { LL_ADC_REG_TRIG_EXT_TIM1_TRGO2 };
		static inline constexpr TriggerSourceOption Timer1Channel1  { LL_ADC_REG_TRIG_EXT_TIM1_CH1 };
		static inline constexpr TriggerSourceOption Timer1Channel2  { LL_ADC_REG_TRIG_EXT_TIM1_CH2 };
		static inline constexpr TriggerSourceOption Timer1Channel3  { LL_ADC_REG_TRIG_EXT_TIM1_CH3 };
		static inline constexpr TriggerSourceOption Timer2Trigger   { LL_ADC_REG_TRIG_EXT_TIM2_TRGO };
		static inline constexpr TriggerSourceOption Timer2Channel1  { LL_ADC_REG_TRIG_EXT_TIM2_CH1 };
		static inline constexpr TriggerSourceOption Timer2Channel2  { LL_ADC_REG_TRIG_EXT_TIM2_CH2 };
		static inline constexpr TriggerSourceOption Timer2Channel3  { LL_ADC_REG_TRIG_EXT_TIM2_CH3 };
		static inline constexpr TriggerSourceOption Timer3Trigger   { LL_ADC_REG_TRIG_EXT_TIM3_TRGO };
		static inline constexpr TriggerSourceOption Timer3Channel1  { LL_ADC_REG_TRIG_EXT_TIM3_CH1 };
		static inline constexpr TriggerSourceOption Timer3Channel4  { LL_ADC_REG_TRIG_EXT_TIM3_CH4 };
		static inline constexpr TriggerSourceOption Timer4Trigger   { LL_ADC_REG_TRIG_EXT_TIM4_TRGO };
		static inline constexpr TriggerSourceOption Timer4Channel1  { LL_ADC_REG_TRIG_EXT_TIM4_CH1 };
		static inline constexpr TriggerSourceOption Timer4Channel4  { LL_ADC_REG_TRIG_EXT_TIM4_CH4 };
		static inline constexpr TriggerSourceOption Timer6Trigger   { LL_ADC_REG_TRIG_EXT_TIM6_TRGO };
		static inline constexpr TriggerSourceOption Timer7Trigger   { LL_ADC_REG_TRIG_EXT_TIM7_TRGO };
		static inline constexpr TriggerSourceOption Timer8Trigger   { LL_ADC_REG_TRIG_EXT_TIM8_TRGO };
		static inline constexpr TriggerSourceOption Timer8Trigger2  { LL_ADC_REG_TRIG_EXT_TIM8_TRGO2 };
		static inline constexpr TriggerSourceOption Timer8Channel1  { LL_ADC_REG_TRIG_EXT_TIM8_CH1 };
		static inline constexpr TriggerSourceOption Timer15Trigger  { LL_ADC_REG_TRIG_EXT_TIM15_TRGO };
		static inline constexpr TriggerSourceOption Timer20Trigger  { LL_ADC_REG_TRIG_EXT_TIM20_TRGO };
		static inline constexpr TriggerSourceOption Timer20Trigger2 { LL_ADC_REG_TRIG_EXT_TIM20_TRGO2 };
		static inline constexpr TriggerSourceOption Timer20Channel1 { LL_ADC_REG_TRIG_EXT_TIM20_CH1 };
		static inline constexpr TriggerSourceOption Timer20Channel2 { LL_ADC_REG_TRIG_EXT_TIM20_CH2 };
		static inline constexpr TriggerSourceOption Timer20Channel3 { LL_ADC_REG_TRIG_EXT_TIM20_CH3 };
		static inline constexpr TriggerSourceOption HrtimTrigger1   { LL_ADC_REG_TRIG_EXT_HRTIM_TRG1 };
		static inline constexpr TriggerSourceOption HrtimTrigger2   { LL_ADC_REG_TRIG_EXT_HRTIM_TRG2 };
		static inline constexpr TriggerSourceOption HrtimTrigger3   { LL_ADC_REG_TRIG_EXT_HRTIM_TRG3 };
		static inline constexpr TriggerSourceOption HrtimTrigger4   { LL_ADC_REG_TRIG_EXT_HRTIM_TRG4 };
		static inline constexpr TriggerSourceOption HrtimTrigger5   { LL_ADC_REG_TRIG_EXT_HRTIM_TRG5 };
		static inline constexpr TriggerSourceOption HrtimTrigger6   { LL_ADC_REG_TRIG_EXT_HRTIM_TRG6 };
		static inline constexpr TriggerSourceOption HrtimTrigger7   { LL_ADC_REG_TRIG_EXT_HRTIM_TRG7 };
		static inline constexpr TriggerSourceOption HrtimTrigger8   { LL_ADC_REG_TRIG_EXT_HRTIM_TRG8 };
		static inline constexpr TriggerSourceOption HrtimTrigger9   { LL_ADC_REG_TRIG_EXT_HRTIM_TRG9 };
		static inline constexpr TriggerSourceOption HrtimTrigger10  { LL_ADC_REG_TRIG_EXT_HRTIM_TRG10 };
		static inline constexpr TriggerSourceOption ExtiLine11      { LL_ADC_REG_TRIG_EXT_EXTI_LINE11 };
		static inline constexpr TriggerSourceOption ExtiLine2       { LL_ADC_REG_TRIG_EXT_EXTI_LINE2 };
		static inline constexpr TriggerSourceOption LptimOut        { LL_ADC_REG_TRIG_EXT_LPTIM_OUT };
	};





public:
	ADCAdapterG4() { }
	ADCAdapterG4(ADC_TypeDef *adc):ADCAdapter(adc) { }



	// A refused call returns busy before the base stores the parameters or writes a register (see CheckRegularGroup).
	ResultStatus ConfigRegularGroup(RegularParameters val, const std::initializer_list<RegularChannel> &regularGroup) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (CheckRegularGroup(regularGroup) != ResultStatus::ok) {
			return ResultStatus::busy;
		}

		return ADCAdapter::ConfigRegularGroup(val, regularGroup);
	}



	ResultStatus ConfigInjectedGroup(const std::initializer_list<InjecteChannel> &injectedGroup) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (CheckInjectedGroup() != ResultStatus::ok) {
			return ResultStatus::busy;
		}

		return ADCAdapter::ConfigInjectedGroup(injectedGroup);
	}



	// Both overloads are overridden, so neither name is hidden. The check runs before the parameters are stored. The base two-argument
	// call then reaches the one-argument override, which checks again: nothing is written by the first check, so the second is harmless.
	ResultStatus ConfigInjectedGroup(InjectedParameters val, const std::initializer_list<InjecteChannel> &injectedGroup) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (CheckInjectedGroup() != ResultStatus::ok) {
			return ResultStatus::busy;
		}

		return ADCAdapter::ConfigInjectedGroup(val, injectedGroup);
	}


	~ADCAdapterG4() {
		if(peripheryState == PeripheryState::initialized) {
			Deinitialization();
		}
	}



#if defined(VHAL_STM32_G4_DMA)
	// Hooks the DMA's transfer complete and error to this group, as ADCAdapterG0 does. A complete transfer ends the group and
	// reports Irq::Conversion once. A DMA error is reported as an overrun, because the data did not reach memory.
	virtual void SetDMA(ADMA *dmaAdapter) override {
		dma = dmaAdapter;
		if (dma != nullptr) {
			dma->SetOnTransferComplete([this]() {
				// Interrupt context: a normal DMA has ended the group, so ADSTP is set without a wait. A circular DMA keeps it running.
				if (!dma->GetParameters().circularMode) {
					RequestRegularStop();
				}
				state = ResultStatus::ready;
				CallInterrupt(Irq::Conversion);
			});
			dma->SetOnError([this]() {
				state = ResultStatus::ready;
				CallError(Error::Overrun);
			});
		}
	}
#endif



	// The analog watchdogs 1 to 3 (RM0440 section 21.4.28). Watchdog 1 compares 12-bit data and guards one channel (CFGR AWD1CH,
	// with AWD1SGL set) or all regular channels. Watchdogs 2 and 3 compare 8-bit data, and take a bit per channel in AWD2CR and
	// AWD3CR, so all channels is the mask of the 19 channels. Thresholds are written as HT in bits 27:16 and LT in bits 11:0 of
	// TR1, and as HT in bits 23:16 and LT in bits 7:0 of TR2 and TR3. At a lower resolution the low bits of a watchdog 1
	// threshold must be zero, so a threshold that would be rounded is refused.
	// Watchdog 1 compares the left-aligned 12-bit data, and watchdogs 2 and 3 compare DATA[11:4] (RM0440 Tables 173 and 174).
	// Thresholds are converted to those widths. TR1 holds HT in bits 27:16 and LT in bits 11:0. TR2 and TR3 hold HT in bits
	// 23:16 and LT in bits 7:0, and all channels of watchdogs 2 and 3 are the 19-bit mask in AWD2CR and AWD3CR.
	virtual ResultStatus SetWatchdog(const WatchdogParameters &val) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (val.number < 1 || val.number > 3) {
			return ResultStatus::invalidParameter;
		}

		if (!val.allChannels && val.channel > 18) {
			return ResultStatus::invalidParameter;
		}

		uint8 compareBits = val.number == 1 ? watchdogOneCompareBits : watchdogTwoThreeCompareBits;
		uint16 low = 0;
		uint16 high = 0;
		if (ConvertWatchdogThresholds(val, compareBits, low, high) != ResultStatus::ok) {
			return ResultStatus::invalidParameter;
		}

		uint32 thresholds = (static_cast<uint32>(high) << 16) | static_cast<uint32>(low);

		// The thresholds are written without a stop: RM0440 section 21.4.10 allows ADC_TRy to change during a conversion, and the note of
		// section 21.4.28 applies the new values from the next conversion. The field notes of sections 21.7.8 to 21.7.10 say ADSTART = 0,
		// which conflicts with those; this port follows 21.4.10 and 21.4.28. The enables, the channel masks and the interrupt enables are
		// the restricted bits. They go in one stop window, opened only when one of them changes, and a refused window writes nothing.
		// The interrupt is enabled last, after the flag is cleared.
		if (val.number == 1) {
			uint32 configurationBits = ADC_CFGR_AWD1EN;
			if (!val.allChannels) {
				configurationBits |= ADC_CFGR_AWD1SGL | (static_cast<uint32>(val.channel) << ADC_CFGR_AWD1CH_Pos);
			}
			bool restrictedChanges = BitsDiffer(adcHandle->CFGR, watchdogOneConfigurationMask, configurationBits)
				|| BitsDiffer(adcHandle->IER, ADC_IER_AWD1IE, ADC_IER_AWD1IE);

			StoppedGroups stopped;
			ResultStatus windowStatus = BeginRestrictedWindow(restrictedChanges, stopped);
			if (windowStatus != ResultStatus::ok) {
				return windowStatus;
			}

			WriteRegisterBits(adcHandle->TR1, watchdogOneThresholdMask, thresholds);
			WriteRegisterBits(adcHandle->CFGR, watchdogOneConfigurationMask, configurationBits);
			LL_ADC_ClearFlag_AWD1(adcHandle);
			WriteRegisterBits(adcHandle->IER, ADC_IER_AWD1IE, ADC_IER_AWD1IE);
			RestartStoppedGroups(stopped);
			return ResultStatus::ok;
		}

		uint32 channelMask = val.allChannels ? allChannelsMask : (1U << val.channel);
		if (val.number == 2) {
			bool restrictedChanges = BitsDiffer(adcHandle->AWD2CR, allChannelsMask, channelMask)
				|| BitsDiffer(adcHandle->IER, ADC_IER_AWD2IE, ADC_IER_AWD2IE);

			StoppedGroups stopped;
			ResultStatus windowStatus = BeginRestrictedWindow(restrictedChanges, stopped);
			if (windowStatus != ResultStatus::ok) {
				return windowStatus;
			}

			WriteRegisterBits(adcHandle->TR2, watchdogTwoThreeThresholdMask, thresholds);
			WriteRegisterBits(adcHandle->AWD2CR, allChannelsMask, channelMask);
			LL_ADC_ClearFlag_AWD2(adcHandle);
			WriteRegisterBits(adcHandle->IER, ADC_IER_AWD2IE, ADC_IER_AWD2IE);
			RestartStoppedGroups(stopped);
			return ResultStatus::ok;
		}

		bool restrictedChanges = BitsDiffer(adcHandle->AWD3CR, allChannelsMask, channelMask)
			|| BitsDiffer(adcHandle->IER, ADC_IER_AWD3IE, ADC_IER_AWD3IE);

		StoppedGroups stopped;
		ResultStatus windowStatus = BeginRestrictedWindow(restrictedChanges, stopped);
		if (windowStatus != ResultStatus::ok) {
			return windowStatus;
		}

		WriteRegisterBits(adcHandle->TR3, watchdogTwoThreeThresholdMask, thresholds);
		WriteRegisterBits(adcHandle->AWD3CR, allChannelsMask, channelMask);
		LL_ADC_ClearFlag_AWD3(adcHandle);
		WriteRegisterBits(adcHandle->IER, ADC_IER_AWD3IE, ADC_IER_AWD3IE);
		RestartStoppedGroups(stopped);
		return ResultStatus::ok;
	}




	virtual ResultStatus DisableWatchdog(uint8 number) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (number < 1 || number > 3) {
			return ResultStatus::invalidParameter;
		}

		return DisableWatchdogUnit(number);
	}




	virtual inline void IrqHandler() override {
		EndSamplingInterrupt();
		ConversionInterrupt();
		InjectedInterrupt();
		WatchDogInterrupt();
		ErrorInterrupt();
	}


	// Stops a running regular group first (ADSTP, then ADSTART is cleared, RM0440 section 21.4.17), then the DMA and the request. The stop is
	// waited for within the timeout. This call returns nothing, so a stop that does not finish is ignored, as the DMA path ignores it.
	virtual void AbortRegular() override {
		static_cast<void>(StopRegularConversion());
#if defined(VHAL_STM32_G4_DMA)
		// Stops the DMA and clears the ADC's request, as ADCAdapterG0 does.
		if (dma != nullptr) {
			dma->Stop();
			// The status is ignored: this call returns nothing, and a stop that times out leaves the request as it was.
			WriteDmaRequest(LL_ADC_REG_DMA_TRANSFER_NONE);
		}
#endif
        LL_ADC_DisableIT_EOC(adcHandle);
		LL_ADC_DisableIT_OVR(adcHandle);
		state = ResultStatus::ready;
	}


	virtual void AbortInjected() override {
		LL_ADC_DisableIT_JEOS(adcHandle);
		LL_ADC_ClearFlag_JEOS(adcHandle);
		LL_ADC_DisableIT_OVR(adcHandle);
		state = ResultStatus::ready;
	}


	// All three watchdogs go in one stop window. This call returns nothing, so a refused or timed-out window leaves the watchdogs enabled.
	virtual void AbortWatchDog() override {
		bool restrictedChanges = BitsDiffer(adcHandle->CFGR, ADC_CFGR_AWD1EN, 0U)
			|| BitsDiffer(adcHandle->AWD2CR, allChannelsMask, 0U)
			|| BitsDiffer(adcHandle->AWD3CR, allChannelsMask, 0U)
			|| BitsDiffer(adcHandle->IER, watchdogInterruptMask, 0U);

		StoppedGroups stopped;
		if (BeginRestrictedWindow(restrictedChanges, stopped) == ResultStatus::ok) {
			WriteRegisterBits(adcHandle->CFGR, ADC_CFGR_AWD1EN, 0U);
			WriteRegisterBits(adcHandle->AWD2CR, allChannelsMask, 0U);
			WriteRegisterBits(adcHandle->AWD3CR, allChannelsMask, 0U);
			WriteRegisterBits(adcHandle->IER, watchdogInterruptMask, 0U);
			LL_ADC_ClearFlag_AWD1(adcHandle);
			LL_ADC_ClearFlag_AWD2(adcHandle);
			LL_ADC_ClearFlag_AWD3(adcHandle);
			RestartStoppedGroups(stopped);
		}
	}


	virtual ResultStatus SetSamplingEvent(bool enable) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (enable) {
			LL_ADC_EnableIT_EOSMP(adcHandle);
		} else {
			LL_ADC_DisableIT_EOSMP(adcHandle);
		}
		return ResultStatus::ok;
	}


	virtual void AbortSampling() override {
		LL_ADC_DisableIT_EOSMP(adcHandle);
		LL_ADC_ClearFlag_EOSMP(adcHandle);
	}

	virtual void AbortConfigurationReady() override {
		// TODO: [VHAL] [ADC] [G4] [ADD SUPPORT]
	}


	virtual ResultStatus Calibration() override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

	    if (LL_ADC_IsEnabled(adcHandle)) {
	        return ResultStatus::notAvailable;
	    }

	    LL_ADC_StartCalibration(adcHandle, LL_ADC_SINGLE_ENDED);

	    while (LL_ADC_IsCalibrationOnGoing(adcHandle));

	    if (LL_ADC_IsCalibrationOnGoing(adcHandle)) {
	        return ResultStatus::error;
	    }

	    return ResultStatus::ok;
	}




	// The software trigger starts the group now. An external trigger is armed: its edge is set and the event starts the group.
	// The end-of-sequence interrupt is enabled, so the group calls onInterrupt(Irq::Injected, 0) when it ends.
	virtual ResultStatus StartInjected() override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (injectedLength == 0) {
			return ResultStatus::noInit;
		}

		LL_ADC_EnableIT_JEOS(adcHandle);
		return ArmInjected();
	}




	virtual Result<uint16> ReadInjected(uint8 rank) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (rank < 1 || rank > 4) {
			return { ResultStatus::invalidParameter };
		}

		return Ok<uint16>(LL_ADC_INJ_ReadConversionData12(adcHandle, injectedRankArray[rank - 1]));
	}




	// Blocking read of the whole group. The end-of-sequence interrupt stays off, so the handler does not clear the flag this
	// read waits for.
	virtual ResultStatus ReadInjectedGroup(std::span<uint16> out) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (injectedLength == 0) {
			return ResultStatus::noInit;
		}

		if (out.size() < static_cast<std::size_t>(injectedLength)) {
			return ResultStatus::invalidParameter;
		}

		if (!LL_ADC_IsEnabled(adcHandle)) {
			LL_ADC_Enable(adcHandle);
			System::DelayUs(stabilizationTime);
		}

		if (!LL_ADC_IsEnabled(adcHandle)) {
			return ResultStatus::notAvailable;
		}

		LL_ADC_DisableIT_JEOS(adcHandle);
		ResultStatus status = ArmInjected();
		if (status != ResultStatus::ok) {
			return status;
		}

		uint32 tickStart = System::GetTick32();
		while (!LL_ADC_IsActiveFlag_JEOS(adcHandle)) {
			if (Ticks::Exceeded(System::GetTick32(), tickStart, timeout)) {
				return ResultStatus::timeout;
			}
		}
		LL_ADC_ClearFlag_JEOS(adcHandle);

		for (uint8 i = 0; i < injectedLength; i++) {
			out[i] = static_cast<uint16>(LL_ADC_INJ_ReadConversionData12(adcHandle, injectedRankArray[i]));
		}

		return ResultStatus::ok;
	}




	// Stops the conversions and the interrupts of this ADC, then resets the instance with LL_ADC_DeInit(), which resets the registers
	// of this instance and no other. That reset also turns the voltage regulator off and leaves the ADC in deep power-down, so the
	// adapter does not call the regulator function itself. The common registers (prescaler, temperature sensor, VREFINT and
	// multimode) are shared, so they stay as they are. A refused reset returns error and keeps the adapter initialized.
	virtual ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if(status != ResultStatus::ok) {
			return status;
		}

		AbortAll();
		if(LL_ADC_DeInit(adcHandle) != ErrorStatus::SUCCESS) {
			return ResultStatus::error;
		}

		for(uint8 &channel : injectedChannels) {
			channel = 0;
		}

		injectedLength = 0;
		dataNeed = 0;
		dataCounter = 0;
		dataPointer = nullptr;
		dataPointerOriginal = nullptr;
		lastData = 0;
		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}



protected:
	inline void ConversionInterrupt() {
        if (!LL_ADC_IsActiveFlag_EOC(adcHandle) || !LL_ADC_IsEnabledIT_EOC(adcHandle)) {
            return;
        }
        LL_ADC_ClearFlag_EOC(adcHandle);

		lastData = ReadConversionData();

		switch (GetResolutionByte()) {
			case 1: *(uint8 *)dataPointer = static_cast<uint8>(lastData);  break;
			case 2: *(uint16*)dataPointer = static_cast<uint16>(lastData); break;
			default: System::Abort();
		}
		dataPointer += GetResolutionByte();

		if (++dataCounter < dataNeed) {
			return;
		}

		if (regularParameters.continuousMode == ContinuousMode::Single) {
			LL_ADC_DisableIT_EOC(adcHandle);
			LL_ADC_DisableIT_OVR(adcHandle);
			dataNeed = 0;
			// The read is over. With a hardware trigger ADSTART stays set after the last conversion (RM0440 section 21.4.15), so ADSTP is set
			// here. A software-triggered group has ADSTART clear already, and nothing is set. This is interrupt context: the stop is not waited for.
			RequestRegularStop();
		}

		dataCounter = 0;
		dataPointer = dataPointerOriginal;
		state = ResultStatus::ready;

		CallInterrupt(Irq::Conversion);
	}





	// The results stay in the JDR registers, which ReadInjected reads. The regular data register is not touched here.
	inline void InjectedInterrupt() {
		if (!LL_ADC_IsActiveFlag_JEOS(adcHandle) || !LL_ADC_IsEnabledIT_JEOS(adcHandle)) {
			return;
		}

		LL_ADC_ClearFlag_JEOS(adcHandle);

		if (injectedParameters.continuousMode == ContinuousMode::Single) {
			LL_ADC_DisableIT_JEOS(adcHandle);
		}

		CallInterrupt(Irq::Injected, 0);
	}





	// The end-of-sampling flag calls onInterrupt(Irq::Sampling, 0) when its interrupt is enabled. The flag is cleared first.
	inline void EndSamplingInterrupt() {
		if (!LL_ADC_IsActiveFlag_EOSMP(adcHandle) || !LL_ADC_IsEnabledIT_EOSMP(adcHandle)) {
			return;
		}
		LL_ADC_ClearFlag_EOSMP(adcHandle);

		CallInterrupt(Irq::Sampling, 0);
	}



	inline void WatchDogInterrupt() {
		if (LL_ADC_IsActiveFlag_AWD1(adcHandle) && LL_ADC_IsEnabledIT_AWD1(adcHandle)) {
			LL_ADC_ClearFlag_AWD1(adcHandle);
			state = ResultStatus::ready;
			CallInterrupt(Irq::Watchdog, 1);
		}

		if (LL_ADC_IsActiveFlag_AWD2(adcHandle) && LL_ADC_IsEnabledIT_AWD2(adcHandle)) {
			LL_ADC_ClearFlag_AWD2(adcHandle);
			state = ResultStatus::ready;
			CallInterrupt(Irq::Watchdog, 2);
		}

		if (LL_ADC_IsActiveFlag_AWD3(adcHandle) && LL_ADC_IsEnabledIT_AWD3(adcHandle)) {
			LL_ADC_ClearFlag_AWD3(adcHandle);
			state = ResultStatus::ready;
			CallInterrupt(Irq::Watchdog, 3);
		}
	}





	inline void ErrorInterrupt() {
		if (!LL_ADC_IsActiveFlag_OVR(adcHandle) || !LL_ADC_IsEnabledIT_OVR(adcHandle)) {
			return;
		}
		LL_ADC_ClearFlag_OVR(adcHandle);

		CallError(Error::Overrun);
	}





	inline uint16 ReadConversionData() {
		return LL_ADC_REG_ReadConversionData12(adcHandle);
	}





protected:
	virtual ResultStatus Initialization() override {
		auto status = BeforeInitialization();
		if(status != ResultStatus::ok) {
			return status;
		}

		LL_ADC_InitTypeDef initDef = {
			.Resolution = CastResolution(),
			.DataAlignment = CastDataAlignment(),
			.LowPowerMode = LL_ADC_LP_MODE_NONE
		};

		if(LL_ADC_Init(adcHandle, &initDef) != ErrorStatus::SUCCESS) {
			return ResultStatus::error;
		}

		LL_ADC_SetGainCompensation(adcHandle, 0);
		LL_ADC_SetOverSamplingScope(adcHandle, LL_ADC_OVS_DISABLE);

		LL_ADC_CommonInitTypeDef initCommon = {
			.CommonClock = LL_ADC_CLOCK_SYNC_PCLK_DIV4, // TODO: CommonClock!

			#if defined(ADC_MULTIMODE_SUPPORT)
				.Multimode = LL_ADC_MULTI_INDEPENDENT, // TODO: Multimode!
				.MultiDMATransfer = LL_ADC_MULTI_REG_DMA_EACH_ADC,
				.MultiTwoSamplingDelay = LL_ADC_MULTI_TWOSMP_DELAY_5CYCLES // TODO: MultiTwoSamplingDelay!
			#endif
		};
		if(LL_ADC_CommonInit(__LL_ADC_COMMON_INSTANCE(adcHandle), &initCommon) != ErrorStatus::SUCCESS) {
			return ResultStatus::error;
		}

		LL_ADC_DisableDeepPowerDown(adcHandle);
		LL_ADC_EnableInternalRegulator(adcHandle);

		System::DelayUs(LL_ADC_DELAY_INTERNAL_REGUL_STAB_US);

		return AfterInitialization();
	}





	// The regular fields are written with the individual setters. They need only ADSTART = 0 (RM0440 section 21.4.10), so they work with
	// the ADC enabled, as a finished read leaves it (section 21.4.15). LL_ADC_REG_Init needs ADEN = 0 and would refuse.
	virtual ResultStatus RegularInitialization(uint8 rankLength) override {
		LL_ADC_REG_SetTriggerSource(adcHandle, regularParameters.triggerSource.Get());
		LL_ADC_REG_SetSequencerLength(adcHandle, CastSequencerLength(rankLength));
		LL_ADC_REG_SetSequencerDiscont(adcHandle, LL_ADC_REG_SEQ_DISCONT_DISABLE);
		LL_ADC_REG_SetContinuousMode(adcHandle, CastContinuousMode(regularParameters.continuousMode));
		LL_ADC_REG_SetDMATransfer(adcHandle, LL_ADC_REG_DMA_TRANSFER_NONE);
		LL_ADC_REG_SetOverrun(adcHandle, LL_ADC_REG_OVR_DATA_PRESERVED);

		// The rank count decides whether a stop of the regular group is allowed while a watchdog is written (BeginRestrictedWindow).
		regularRankLength = rankLength;

		// An external trigger needs its edge in EXTEN. The conversion then starts with ADSTART at that edge (RM0440 section 21.4.18).
		if (regularParameters.triggerSource.Get() != LL_ADC_REG_TRIG_SOFTWARE) {
			LL_ADC_REG_SetTriggerEdge(adcHandle, LL_ADC_REG_TRIG_EXT_RISING);
		}

		LL_ADC_SetGainCompensation(adcHandle, 0);
		LL_ADC_SetOverSamplingScope(adcHandle, LL_ADC_OVS_DISABLE);

		return ResultStatus::ok;
	}





	// Writes the injected sequence. JL holds the length minus one, and rank r takes JSQr, so the channels fill the first slots
	// (RM0440 section 21.7.16).
	virtual ResultStatus InjectedInitialization(uint8 rankLength) override {
		if (rankLength < 1 || rankLength > 4) {
			return ResultStatus::invalidParameter;
		}

		LL_ADC_INJ_SetTriggerSource(adcHandle, injectedParameters.triggerSource.Get());
		LL_ADC_INJ_SetSequencerLength(adcHandle, injectedLengthArray[rankLength - 1]);

		for (uint8 i = 0; i < rankLength; i++) {
			LL_ADC_INJ_SetSequencerRanks(adcHandle, injectedRankArray[i], CastChannel(injectedChannels[i]));
		}

		injectedLength = rankLength;
		return ResultStatus::ok;
	}




	virtual ResultStatus ReadByteArray(uint8* buffer, uint16 size) override {
	    if (state != ResultStatus::ready) {
	        return ResultStatus::busy;
	    }

	    // A group left running is stopped and waited for before a new one starts: ADSTART and ADSTP are clear first (RM0440 sections 21.4.10
	    // and 21.4.15). A stop the last read left pending is waited for and not issued again.
	    if (StopRegularConversion() != ResultStatus::ok) {
	        return ResultStatus::timeout;
	    }

	    if (!LL_ADC_IsEnabled(adcHandle)) {
	        LL_ADC_Enable(adcHandle);
	        System::DelayUs(stabilizationTime);
	    }

	    if (!LL_ADC_IsEnabled(adcHandle)) {
	        return ResultStatus::notAvailable;
	    }

	    state = ResultStatus::busy;
	    dataNeed = size / GetResolutionByte();
	    dataCounter = 0;
	    dataPointer = buffer;

	    // A one-shot DMA read freezes ADC_DR once its transfer completes (RM0440 section 21.4.26), so the polled read runs with the
	    // ADC's request off. Nothing is restored: a read that is not a DMA read leaves the request clear.
	    ResultStatus requestStatus = WriteDmaRequest(LL_ADC_REG_DMA_TRANSFER_NONE);
	    if (requestStatus != ResultStatus::ok) {
	        state = ResultStatus::ready;
	        return requestStatus;
	    }
	    uint32 tickStart = System::GetTick32();

	    LL_ADC_ClearFlag_EOC(adcHandle);
	    LL_ADC_ClearFlag_EOS(adcHandle);
	    LL_ADC_ClearFlag_OVR(adcHandle);

	    LL_ADC_REG_StartConversion(adcHandle);

	    for (dataCounter = 0; dataCounter < dataNeed; dataCounter++) {
	        while (!LL_ADC_IsActiveFlag_EOC(adcHandle)) {
	            if (Ticks::Exceeded(System::GetTick32(), tickStart, timeout)) {
	                // The read fails with timeout, but a hardware trigger that never came leaves the group armed (ADSTART set). It is stopped
	                // here, in thread context, so a later trigger converts nothing. The stop result is ignored: the read already failed.
	                static_cast<void>(StopRegularConversion());
	                state = ResultStatus::ready;
	                return ResultStatus::timeout;
	            }
	        }

	        lastData = ReadConversionData();

	        switch (GetResolutionByte()) {
	            case 1: *(uint8*)dataPointer = static_cast<uint8>(lastData);  break;
	            case 2: *(uint16*)dataPointer = static_cast<uint16>(lastData); break;
	            default: System::Abort();
	        }
	        dataPointer += GetResolutionByte();
	    }

	    if (LL_ADC_REG_IsTriggerSourceSWStart(adcHandle) && regularParameters.continuousMode == ContinuousMode::Single) {
	        if (LL_ADC_IsActiveFlag_EOC(adcHandle)) {
	            if (LL_ADC_REG_IsConversionOngoing(adcHandle)) {
	                CallError(Error::AdcConfig);
	            }
	        }
	    }

	    LL_ADC_ClearFlag_EOC(adcHandle);
	    LL_ADC_ClearFlag_EOS(adcHandle);

	    // The read is over. With a hardware trigger, or in continuous mode, ADSTART stays set after the last conversion (RM0440 section 21.4.15),
	    // so the group is stopped here, in thread context, and the stop is waited for. A stop that does not finish ends the read with timeout.
	    if (StopRegularConversion() != ResultStatus::ok) {
	        state = ResultStatus::ready;
	        return ResultStatus::timeout;
	    }

	    state = ResultStatus::ready;
	    return ResultStatus::ok;
	}






	virtual ResultStatus ReadByteArrayAsync(uint8 *buffer, uint16 size) override {
		if (state != ResultStatus::ready) {
			return ResultStatus::busy;
		}

#if defined(VHAL_STM32_G4_DMA)
		// A refused DMA is refused before the ADC is touched: nothing is enabled, started or written.
		if (dma != nullptr) {
			ResultStatus dmaCheck = CheckDma();
			if (dmaCheck != ResultStatus::ok) {
				return dmaCheck;
			}
		}
#endif

		if (!LL_ADC_IsEnabled(adcHandle)) {
			LL_ADC_Enable(adcHandle);
			System::DelayUs(stabilizationTime);
		}

		if (!LL_ADC_IsEnabled(adcHandle)) {
			return ResultStatus::notAvailable;
		}

		// A group left running is stopped and waited for before a new one starts: ADSTART and ADSTP are clear first (RM0440 sections 21.4.10
		// and 21.4.15). A stop the last read left pending is waited for and not issued again.
		if (StopRegularConversion() != ResultStatus::ok) {
			return ResultStatus::timeout;
		}

		state = ResultStatus::busy;
		dataNeed = size / GetResolutionByte();
		dataCounter = 0;
		dataPointer = buffer;
		dataPointerOriginal = buffer;


		LL_ADC_ClearFlag_EOC(adcHandle);
		LL_ADC_ClearFlag_OVR(adcHandle);

#if defined(VHAL_STM32_G4_DMA)
		if (dma != nullptr) {
			// The DMA reads ADC_DR into the buffer. Its count is in bytes, and CheckDma() has matched its item to the resolution.
			uint32 adcDataAddress = LL_ADC_DMA_GetRegAddr(adcHandle, LL_ADC_DMA_REG_REGULAR_DATA);
			ResultStatus dmaStatus = dma->Start(
				reinterpret_cast<const uint8*>(static_cast<std::uintptr_t>(adcDataAddress)),
				buffer,
				static_cast<uint32>(dataNeed) * static_cast<uint32>(GetResolutionByte())
			);
			if (dmaStatus != ResultStatus::ok) {
				state = ResultStatus::ready;
				return dmaStatus;
			}

			// The request mode follows the DMA's circular mode, not the ADC's continuous mode (RM0440 section 21.4.26). One shot
			// (DMACFG = 0) suits a DMA with a fixed count, and circular (DMACFG = 1) a circular DMA. The bits are written here,
			// before ADSTART, as RM0440 section 21.7.4 requires. An overrun is reported in DMA mode too.
			ResultStatus requestStatus = WriteDmaRequest(
				dma->GetParameters().circularMode ? LL_ADC_REG_DMA_TRANSFER_UNLIMITED : LL_ADC_REG_DMA_TRANSFER_LIMITED
			);
			if (requestStatus != ResultStatus::ok) {
				dma->Stop();
				state = ResultStatus::ready;
				return requestStatus;
			}
			LL_ADC_EnableIT_OVR(adcHandle);

			// ADSTART is set for both sources: an external trigger is armed by it and starts the conversion at its edge (RM0440 21.4.15).
			LL_ADC_REG_StartConversion(adcHandle);

			return ResultStatus::ok;
		}
#endif

		// A read that is not a DMA read clears the request (RM0440 section 21.7.4). Nothing is restored: the read ends at its interrupt.
		ResultStatus requestStatus = WriteDmaRequest(LL_ADC_REG_DMA_TRANSFER_NONE);
		if (requestStatus != ResultStatus::ok) {
			state = ResultStatus::ready;
			return requestStatus;
		}

		LL_ADC_EnableIT_EOC(adcHandle);
		LL_ADC_EnableIT_OVR(adcHandle);


		// ADSTART is set for both sources: an external trigger is armed by it and starts the conversion at its edge (RM0440 21.4.15).
		LL_ADC_REG_StartConversion(adcHandle);

		return ResultStatus::ok;
	}



	// The channel is kept until InjectedInitialization writes JSQR, which needs the length of the group. The sampling time goes
	// to SMPR now.
	virtual Result<uint32> SetInjectedChannel(const InjecteChannel &channel, uint8 rank) override {
		if (rank < 1 || rank > 4) {
			return { ResultStatus::invalidParameter };
		}

		uint32 outSamplingTimeNs = 0;
		uint32 samplingTime = CastSamplingTime(channel.maxSamplingTimeNs, outSamplingTimeNs);

		injectedChannels[rank - 1] = channel.channel;
		LL_ADC_SetChannelSamplingTime(adcHandle, CastChannel(channel.channel), samplingTime);

		return Ok<uint32>(outSamplingTimeNs);
	}



	virtual Result<uint32> SetRegularChannel(const RegularChannel &channel, uint8 rank) override {
		uint32 outSamplingTimeNs = 0;
		uint32 samplingTime = CastSamplingTime(channel.maxSamplingTimeNs, outSamplingTimeNs);

		LL_ADC_REG_SetSequencerRanks(adcHandle, CastRank(rank), CastChannel(channel.channel));
		LL_ADC_SetChannelSamplingTime(adcHandle, CastChannel(channel.channel), samplingTime);
		// DIFSEL is written only for a channel that is differential now: a single-ended channel is left alone, so an enabled ADC
		// (which a finished read leaves) is not asked for a write it forbids (RM0440 section 21.7.21).
		if (LL_ADC_GetChannelSingleDiff(adcHandle, CastChannel(channel.channel)) != 0U) {
			LL_ADC_SetChannelSingleDiff(adcHandle, CastChannel(channel.channel), LL_ADC_SINGLE_ENDED);
		}

		return Ok<uint32>(outSamplingTimeNs);
	}



private:
	// Busy when the hardware forbids a regular write now (RM0440). SMPR needs ADSTART = 0 and JADSTART = 0 (section 21.7.6), SQR needs
	// ADSTART = 0 (sections 21.7.11 to 21.7.14), and DIFSEL needs ADEN = 0 (section 21.7.21) for a channel that is differential now.
	// Called before the configuration stores or writes anything.
	ResultStatus CheckRegularGroup(const std::initializer_list<RegularChannel> &regularGroup) {
		if (CheckRegularIdle() != ResultStatus::ok) {
			return ResultStatus::busy;
		}

		if (LL_ADC_INJ_IsConversionOngoing(adcHandle)) {
			return ResultStatus::busy;
		}

		if (LL_ADC_IsEnabled(adcHandle) == 0U) {
			return ResultStatus::ok;
		}

		for (auto &channel : regularGroup) {
			if (LL_ADC_GetChannelSingleDiff(adcHandle, CastChannel(channel.channel)) != 0U) {
				return ResultStatus::busy;
			}
		}

		return ResultStatus::ok;
	}


	// Busy when the injected group runs: JSQR needs JADSTART = 0 (RM0440 section 21.7.16). Also busy while the regular group runs, because the
	// injected sampling times are written to SMPR, which needs ADSTART = 0 (section 21.7.6). A stop already pending is waited for by
	// CheckRegularIdle. Called before the configuration stores or writes anything.
	ResultStatus CheckInjectedGroup() {
		if (LL_ADC_INJ_IsConversionOngoing(adcHandle)) {
			return ResultStatus::busy;
		}

		if (CheckRegularIdle() != ResultStatus::ok) {
			return ResultStatus::busy;
		}

		return ResultStatus::ok;
	}


	// Sets ADSTP on a regular conversion that runs and has no stop pending. ADSTP is effective only while ADSTART = 1, and a pending
	// ADSTP is not set again (RM0440 section 21.4.10). It does not wait, so the interrupt may call it.
	void RequestRegularStop() {
		if (LL_ADC_REG_IsConversionOngoing(adcHandle) && !LL_ADC_REG_IsStopConversionOngoing(adcHandle)) {
			LL_ADC_REG_StopConversion(adcHandle);
		}
	}


	// Waits, within the timeout, until ADSTART and ADSTP are both clear: the hardware clears them when a stop is done (RM0440 sections 21.4.15
	// and 21.4.17). It waits for nothing else, so a group that runs with no stop pending must be stopped by the caller first. Thread context only.
	ResultStatus AwaitRegularIdle() {
		uint32 tickStart = System::GetTick32();
		while (LL_ADC_REG_IsConversionOngoing(adcHandle) || LL_ADC_REG_IsStopConversionOngoing(adcHandle)) {
			if (Ticks::Exceeded(System::GetTick32(), tickStart, timeout)) {
				return ResultStatus::timeout;
			}
		}

		return ResultStatus::ok;
	}


	// Waits for a stop that a read end left pending, and does not issue it again or restart the group: the read has already ended.
	ResultStatus AwaitPendingStop() {
		if (!LL_ADC_REG_IsStopConversionOngoing(adcHandle)) {
			return ResultStatus::ok;
		}

		return AwaitRegularIdle();
	}


	// Busy unless the regular group is idle. A read that ended with a stop pending is waited for (the stop is not issued again). A group
	// that still runs with no stop pending is busy: it is not stopped here, so the read keeps its state (the caller stops it with AbortRegular).
	ResultStatus CheckRegularIdle() {
		if (!LL_ADC_REG_IsConversionOngoing(adcHandle)) {
			return ResultStatus::ok;
		}

		if (LL_ADC_REG_IsStopConversionOngoing(adcHandle) && AwaitPendingStop() != ResultStatus::ok) {
			return ResultStatus::busy;
		}

		return LL_ADC_REG_IsConversionOngoing(adcHandle) ? ResultStatus::busy : ResultStatus::ok;
	}


	// Stops a running regular conversion and waits within the timeout until it is idle. A stop already pending is waited for, not issued again.
	// Thread context only: the wait reads the millisecond tick.
	ResultStatus StopRegularConversion() {
		RequestRegularStop();
		return AwaitRegularIdle();
	}



	// Stops a running injected conversion and waits until JADSTART is clear. JADSTP stops it, and the hardware clears JADSTP and
	// JADSTART when the stop is done (RM0440 section 21.4.17). The wait is bounded by the timeout.
	ResultStatus StopInjectedConversion() {
		LL_ADC_INJ_StopConversion(adcHandle);

		uint32 tickStart = System::GetTick32();
		while (LL_ADC_INJ_IsConversionOngoing(adcHandle)) {
			if (Ticks::Exceeded(System::GetTick32(), tickStart, timeout)) {
				return ResultStatus::timeout;
			}
		}

		return ResultStatus::ok;
	}



	// The groups that a stop window stopped. A group that was idle is not in it, so it is not started again.
	struct StoppedGroups {
		bool regular = false;
		bool injected = false;
	};



	// True when the bits that the mask selects differ from the wanted bits.
	template<typename Register>
	static bool BitsDiffer(const Register &reg, uint32 mask, uint32 bits) {
		return (reg & mask) != (bits & mask);
	}



	// Writes the bits that the mask selects and keeps the others. It is used inside a stop window, or for a register that needs no window
	// (the thresholds, RM0440 section 21.4.10).
	template<typename Register>
	static void WriteRegisterBits(Register &reg, uint32 mask, uint32 bits) {
		reg = (reg & ~mask) | (bits & mask);
	}



	// Opens the window for the restricted watchdog writes (RM0440 sections 21.7.2, 21.7.4, 21.7.19 and 21.7.20). Nothing is stopped when no
	// restricted bit changes. A regular conversion of more than one rank is refused with busy and nothing is written: a stop resets the
	// scan sequence (section 21.4.17), so the data would be misaligned. A regular conversion of one rank is stopped, and its one conversion
	// in the gap is lost. A stop that does not finish returns timeout, and nothing is written.
	ResultStatus BeginRestrictedWindow(bool restrictedChanges, StoppedGroups &stopped) {
		stopped.regular = false;
		stopped.injected = false;
		if (!restrictedChanges) {
			return ResultStatus::ok;
		}

		if (AwaitPendingStop() != ResultStatus::ok) {
			return ResultStatus::timeout;
		}

		if (regularRankLength > 1 && LL_ADC_REG_IsConversionOngoing(adcHandle)) {
			return ResultStatus::busy;
		}

		return StopRunningGroups(stopped);
	}



	// Stops each group that runs, once, and records which ones. A regular stop that does not finish abandons the read (state ready). An
	// injected stop that does not finish starts again the regular group that this call stopped, so the read keeps running, and returns
	// timeout. A stop is bounded by the timeout; ADSTP and JADSTP are cleared by the hardware when the stop is done (section 21.4.17).
	ResultStatus StopRunningGroups(StoppedGroups &stopped) {
		// A stop that a read end left pending is waited for, and the group is not stopped or restarted again: the read has already ended.
		if (AwaitPendingStop() != ResultStatus::ok) {
			state = ResultStatus::ready;
			return ResultStatus::timeout;
		}

		if (LL_ADC_REG_IsConversionOngoing(adcHandle)) {
			if (StopRegularConversion() != ResultStatus::ok) {
				state = ResultStatus::ready;
				return ResultStatus::timeout;
			}
			stopped.regular = true;
		}

		if (LL_ADC_INJ_IsConversionOngoing(adcHandle)) {
			if (StopInjectedConversion() != ResultStatus::ok) {
				RestartStoppedGroups(stopped);
				return ResultStatus::timeout;
			}
			stopped.injected = true;
		}

		return ResultStatus::ok;
	}



	// Starts again the groups that a stop window stopped, with ADSTART or JADSTART (section 21.4.15). The read keeps its state and its
	// counters; the conversions during the gap are lost.
	void RestartStoppedGroups(const StoppedGroups &stopped) {
		if (stopped.injected) {
			LL_ADC_INJ_StartConversion(adcHandle);
		}
		if (stopped.regular) {
			LL_ADC_REG_StartConversion(adcHandle);
		}
	}



	// Writes DMACFG and DMAEN. RM0440 section 21.7.4 allows them to be written only while ADSTART = 0 and JADSTART = 0, so a running
	// regular group and a running injected group are stopped first. The regular group is not started again: the read that asked for the
	// request starts its own conversion. The injected group is started again. A write that changes nothing is not made.
	ResultStatus WriteDmaRequest(uint32 transfer) {
		if (LL_ADC_REG_GetDMATransfer(adcHandle) == transfer) {
			return ResultStatus::ok;
		}

		StoppedGroups stopped;
		ResultStatus status = StopRunningGroups(stopped);
		if (status != ResultStatus::ok) {
			return status;
		}

		LL_ADC_REG_SetDMATransfer(adcHandle, transfer);
		if (stopped.injected) {
			LL_ADC_INJ_StartConversion(adcHandle);
		}
		return ResultStatus::ok;
	}



#if defined(VHAL_STM32_G4_DMA)
	// The DMA must serve this instance and move the regular data the way the ADC reads it: its request is the instance's DMAMUX
	// request, it moves peripheral to memory, its peripheral address is fixed (RM0440 section 21.4.26), and its item is one sample.
	// That item is a byte at 6 and 8 bits and a halfword at 10 and 12 bits. A byte read of the left-aligned register would take
	// the wrong bits, so 6 and 8 bits with left alignment are refused. Every refusal is invalidParameter.
	ResultStatus CheckDma() {
		if (GetResolutionByte() == 1 && parameters.dataAlignment == DataAlignment::Left) {
			return ResultStatus::invalidParameter;
		}

		uint32 request = 0;
		if (InstanceDmaRequest(request) != ResultStatus::ok) {
			return ResultStatus::invalidParameter;
		}

		if (dma->GetParameters().addressMode != ADMA::AddressMode::FixedToIncrementing) {
			return ResultStatus::invalidParameter;
		}

		ADMA::DataWidth width = (GetResolutionByte() == 1) ? ADMA::DataWidth::B8 : ADMA::DataWidth::B16;
		return dma->CheckPeripheral(request, ADMA::Direction::PeripheralToMemory, width);
	}



	// The DMAMUX request of this instance (RM0440 section 13.3.2, Table 93): ADC1 is request 5, and ADC2 to ADC5 are requests 36 to
	// 39. An instance that the device does not define has no request.
	ResultStatus InstanceDmaRequest(uint32 &request) const {
		if (adcHandle == ADC1) {
			request = ADMA::Peripheral::Adc1.Get();
			return ResultStatus::ok;
		}
#if defined(ADC2)
		if (adcHandle == ADC2) {
			request = ADMA::Peripheral::Adc2.Get();
			return ResultStatus::ok;
		}
#endif
#if defined(ADC3)
		if (adcHandle == ADC3) {
			request = ADMA::Peripheral::Adc3.Get();
			return ResultStatus::ok;
		}
#endif
#if defined(ADC4)
		if (adcHandle == ADC4) {
			request = ADMA::Peripheral::Adc4.Get();
			return ResultStatus::ok;
		}
#endif
#if defined(ADC5)
		if (adcHandle == ADC5) {
			request = ADMA::Peripheral::Adc5.Get();
			return ResultStatus::ok;
		}
#endif
		return ResultStatus::invalidParameter;
	}
#endif



	constexpr uint32 CastResolution() const {
		switch (parameters.resolution) {
			case Resolution::B12: return LL_ADC_RESOLUTION_12B;
			case Resolution::B10: return LL_ADC_RESOLUTION_10B;
			case Resolution::B8: return LL_ADC_RESOLUTION_8B;
			case Resolution::B6: return LL_ADC_RESOLUTION_6B;

			case Resolution::B14:
			case Resolution::B16:
				System::Abort();
		}
		System::Abort();
		return 0;
	}



	constexpr uint32 CastDataAlignment() const {
		switch (parameters.dataAlignment) {
			case DataAlignment::Right: return LL_ADC_DATA_ALIGN_RIGHT;
			case DataAlignment::Left: return LL_ADC_DATA_ALIGN_LEFT;
		}
		System::Abort();
		return 0;
	}





	constexpr uint32 CastContinuousMode(ContinuousMode val) const {
		switch (val) {
			case ContinuousMode::Continuous: return LL_ADC_REG_CONV_CONTINUOUS;
			case ContinuousMode::Single: return LL_ADC_REG_CONV_SINGLE;
		}
		System::Abort();
		return 0;
	}



	constexpr uint32 CastSequencerLength(uint8 val) const {
		SystemAssert(val <= 16 && val >= 1);
		return sequencerLengthArray[val - 1];
	}



	constexpr uint32 CastRank(uint8 val) const {
		SystemAssert(val <= 16 && val >= 1);
		return rankArray[val - 1];
	}



	constexpr uint32 CastChannel(uint8 val) const {
		SystemAssert(val <= 18 && val >= 0);
		return channelArray[val];
	}



	uint32 CastSamplingTime(uint32 maxSamplingTimeNs, uint32 &outSamplingTimeNs) {
		static const uint8 arraySize = 8;
		struct SamplingElement { uint32 reg; uint32 val; };
		static const SamplingElement samplingArray[arraySize] = {
			{ LL_ADC_SAMPLINGTIME_2CYCLES_5, 	2500   },
			{ LL_ADC_SAMPLINGTIME_6CYCLES_5,	6500   },
			{ LL_ADC_SAMPLINGTIME_12CYCLES_5, 	12500  },
			{ LL_ADC_SAMPLINGTIME_24CYCLES_5, 	24500  },
			{ LL_ADC_SAMPLINGTIME_47CYCLES_5, 	47500  },
			{ LL_ADC_SAMPLINGTIME_92CYCLES_5,	92500  },
			{ LL_ADC_SAMPLINGTIME_247CYCLES_5, 	247500 },
			{ LL_ADC_SAMPLINGTIME_640CYCLES_5,	640500 }
		};


		if(maxSamplingTimeNs == 0) {
			outSamplingTimeNs = samplingArray[0].val;
			return samplingArray[0].reg;
		}

		for (uint8 i = 0; i < arraySize; i++) {
			if(maxSamplingTimeNs <= samplingArray[i].val) {
				outSamplingTimeNs = samplingArray[i].val;
				return samplingArray[i].reg;
			}
		}

		outSamplingTimeNs = samplingArray[arraySize - 1].val;
		return samplingArray[arraySize - 1].reg;
	}
};
