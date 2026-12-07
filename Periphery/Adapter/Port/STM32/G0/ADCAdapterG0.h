#pragma once
#include <Adapter/ADCAdapter.h>
#include <Utilities/Time/Ticks.h>
#if defined(VHAL_STM32_G0_DMA)
	#include "DMAAdapterG0.h"
#endif


using AADC = class ADCAdapterG0;


#if defined(VHAL_STM32_G0_DMA)
class ADCAdapterG0: public ADCAdapter<ADC_TypeDef, ADMA> {
#else
class ADCAdapterG0: public ADCAdapter<ADC_TypeDef> {
#endif
protected:
	constexpr static uint32 stabilizationTime = 3;
	constexpr static uint32 allChannelsMask = 0x7FFFF;
	constexpr static uint8 watchdogCompareBits = 12;
	constexpr static uint32 tempSensorStabilizationTime = 3;
	constexpr static uint32 dmaRequestMask = ADC_CFGR1_DMAEN | ADC_CFGR1_DMACFG;
	constexpr static uint32 watchdogOneMask = ADC_CFGR1_AWD1EN | ADC_CFGR1_AWD1SGL | ADC_CFGR1_AWD1CH;
	constexpr static uint32 watchdogInterruptMask = ADC_IER_AWD1IE | ADC_IER_AWD2IE | ADC_IER_AWD3IE;

	uint8 regularRankLength = 1;


public:
	struct TriggerSource {
		static inline constexpr TriggerSourceOption Software        { LL_ADC_REG_TRIG_SOFTWARE };
		static inline constexpr TriggerSourceOption Timer1Trigger2  { LL_ADC_REG_TRIG_EXT_TIM1_TRGO2 };
		static inline constexpr TriggerSourceOption Timer1Channel4  { LL_ADC_REG_TRIG_EXT_TIM1_CH4 };
	#if defined(TIM2)
		static inline constexpr TriggerSourceOption Timer2Trigger   { LL_ADC_REG_TRIG_EXT_TIM2_TRGO };
	#endif
		static inline constexpr TriggerSourceOption Timer3Trigger   { LL_ADC_REG_TRIG_EXT_TIM3_TRGO };
	#if defined(TIM4)
		static inline constexpr TriggerSourceOption Timer4Trigger   { LL_ADC_REG_TRIG_EXT_TIM4_TRGO };
	#endif
	#if defined(TIM6)
		static inline constexpr TriggerSourceOption Timer6Trigger   { LL_ADC_REG_TRIG_EXT_TIM6_TRGO };
	#endif
	#if defined(TIM15)
		static inline constexpr TriggerSourceOption Timer15Trigger  { LL_ADC_REG_TRIG_EXT_TIM15_TRGO };
	#endif
		static inline constexpr TriggerSourceOption InterruptLine11 { LL_ADC_REG_TRIG_EXT_EXTI_LINE11 };
	};




public:
	ADCAdapterG0() { }
	ADCAdapterG0(ADC_TypeDef *adc):ADCAdapter(adc) { }



	// A refused call returns busy before the base stores the parameters or writes a register (see CheckRegularGroup).
	ResultStatus ConfigRegularGroup(RegularParameters val, const std::initializer_list<RegularChannel> &regularGroup) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (CheckRegularGroup() != ResultStatus::ok) {
			return ResultStatus::busy;
		}

		return ADCAdapter::ConfigRegularGroup(val, regularGroup);
	}


	~ADCAdapterG0() {
		if(peripheryState == PeripheryState::initialized) {
			Deinitialization();
		}
	}


#if defined(VHAL_STM32_G0_DMA)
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


	// The analog watchdogs 1 to 3 (RM0444 section 15.7). Watchdog 1 guards one channel (CFGR1 AWD1CH, with AWD1SGL set) or all
	// regular channels. Watchdogs 2 and 3 take a bit per channel in AWD2CR and AWD3CR, so one channel is one bit and all
	// channels is the mask of the 19 channels. The thresholds are 12 bits (AWDxTR: HT in bits 27:16, LT in bits 11:0), and at a
	// lower resolution their low bits must be zero, so a threshold that would be rounded is refused.
	// Every G0 watchdog compares the left-aligned 12-bit data (RM0444 Table 77 and section 15.7.2), so the thresholds are
	// converted to 12 bits, and the register holds HT in bits 27:16 and LT in bits 11:0.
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

		uint16 low = 0;
		uint16 high = 0;
		if (ConvertWatchdogThresholds(val, watchdogCompareBits, low, high) != ResultStatus::ok) {
			return ResultStatus::invalidParameter;
		}

		uint32 thresholds = (static_cast<uint32>(high) << 16) | static_cast<uint32>(low);

		// The thresholds have no write condition (RM0444 section 15.7.4), so they are written without a stop. The enables and the channel
		// masks are written while ADEN = 0 (sections 15.12.4, 15.12.13 and 15.12.14), and the interrupt enable while ADSTART = 0 (section
		// 15.12.2). Those restricted bits go in one window, opened only when one of them changes. A refused window writes nothing.
		uint32 channelMask = val.allChannels ? allChannelsMask : (1U << val.channel);
		if (val.number == 1) {
			uint32 watchdogBits = ADC_CFGR1_AWD1EN;
			if (!val.allChannels) {
				watchdogBits |= ADC_CFGR1_AWD1SGL | (static_cast<uint32>(val.channel) << ADC_CFGR1_AWD1CH_Pos);
			}
			bool enableChanges = BitsDiffer(adcHandle->CFGR1, watchdogOneMask, watchdogBits);
			bool runningChanges = BitsDiffer(adcHandle->IER, ADC_IER_AWD1IE, ADC_IER_AWD1IE);

			RestrictedWindow window;
			ResultStatus windowStatus = BeginRestrictedWindow(enableChanges, runningChanges, window);
			if (windowStatus != ResultStatus::ok) {
				return windowStatus;
			}

			adcHandle->AWD1TR = thresholds;
			WriteRegisterBits(adcHandle->CFGR1, watchdogOneMask, watchdogBits);
			LL_ADC_ClearFlag_AWD1(adcHandle);
			WriteRegisterBits(adcHandle->IER, ADC_IER_AWD1IE, ADC_IER_AWD1IE);
			return EndRestrictedWindow(window);
		}

		if (val.number == 2) {
			bool enableChanges = BitsDiffer(adcHandle->AWD2CR, allChannelsMask, channelMask);
			bool runningChanges = BitsDiffer(adcHandle->IER, ADC_IER_AWD2IE, ADC_IER_AWD2IE);

			RestrictedWindow window;
			ResultStatus windowStatus = BeginRestrictedWindow(enableChanges, runningChanges, window);
			if (windowStatus != ResultStatus::ok) {
				return windowStatus;
			}

			adcHandle->AWD2TR = thresholds;
			WriteRegisterBits(adcHandle->AWD2CR, allChannelsMask, channelMask);
			LL_ADC_ClearFlag_AWD2(adcHandle);
			WriteRegisterBits(adcHandle->IER, ADC_IER_AWD2IE, ADC_IER_AWD2IE);
			return EndRestrictedWindow(window);
		}

		bool enableChanges = BitsDiffer(adcHandle->AWD3CR, allChannelsMask, channelMask);
		bool runningChanges = BitsDiffer(adcHandle->IER, ADC_IER_AWD3IE, ADC_IER_AWD3IE);

		RestrictedWindow window;
		ResultStatus windowStatus = BeginRestrictedWindow(enableChanges, runningChanges, window);
		if (windowStatus != ResultStatus::ok) {
			return windowStatus;
		}

		adcHandle->AWD3TR = thresholds;
		WriteRegisterBits(adcHandle->AWD3CR, allChannelsMask, channelMask);
		LL_ADC_ClearFlag_AWD3(adcHandle);
		WriteRegisterBits(adcHandle->IER, ADC_IER_AWD3IE, ADC_IER_AWD3IE);
		return EndRestrictedWindow(window);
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
		WatchDogInterrupt();
		ErrorInterrupt();
		ConfigurationReady();
	}


	// A running regular group is stopped first (ADSTP, RM0444 section 15.3.14), and the stop is waited for within the timeout. This call returns
	// nothing, so a stop that does not finish is ignored.
	virtual void AbortRegular() override {
		static_cast<void>(StopRegularConversion());
#if defined(VHAL_STM32_G0_DMA)
		if (dma != nullptr) {
			dma->Stop();
		}
#endif
		// The request is cleared through WriteConfigurationRegisterBits, which stops a running group and disables the ADC while the
		// request is set (RM0444 section 15.12.4). This is a void call, so a timeout of that wait is not reported.
		static_cast<void>(WriteConfigurationRegisterBits(dmaRequestMask, LL_ADC_REG_DMA_TRANSFER_NONE));
		LL_ADC_DisableIT_EOC(adcHandle);
		LL_ADC_DisableIT_EOS(adcHandle);
		LL_ADC_DisableIT_OVR(adcHandle);
		state = ResultStatus::ready;
	}


	virtual void AbortInjected() override { }


	// All three watchdogs go in one window. This call returns nothing, so a refused or timed-out window leaves the watchdogs enabled.
	virtual void AbortWatchDog() override {
		bool enableChanges = BitsDiffer(adcHandle->CFGR1, watchdogOneMask, 0U)
			|| BitsDiffer(adcHandle->AWD2CR, allChannelsMask, 0U)
			|| BitsDiffer(adcHandle->AWD3CR, allChannelsMask, 0U);
		bool runningChanges = BitsDiffer(adcHandle->IER, watchdogInterruptMask, 0U);

		RestrictedWindow window;
		if (BeginRestrictedWindow(enableChanges, runningChanges, window) == ResultStatus::ok) {
			WriteRegisterBits(adcHandle->CFGR1, watchdogOneMask, 0U);
			WriteRegisterBits(adcHandle->AWD2CR, allChannelsMask, 0U);
			WriteRegisterBits(adcHandle->AWD3CR, allChannelsMask, 0U);
			WriteRegisterBits(adcHandle->IER, watchdogInterruptMask, 0U);
			LL_ADC_ClearFlag_AWD1(adcHandle);
			LL_ADC_ClearFlag_AWD2(adcHandle);
			LL_ADC_ClearFlag_AWD3(adcHandle);
			static_cast<void>(EndRestrictedWindow(window));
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
		state = ResultStatus::ready;
	}


	virtual void AbortConfigurationReady() override {

		state = ResultStatus::ready;
	}





	virtual ResultStatus Calibration() override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (state != ResultStatus::ready) {
			return ResultStatus::busy;
		}
		state = ResultStatus::busy;

		DisableCorrect();

		if (LL_ADC_IsEnabled(adcHandle)) {
			return ResultStatus::notAvailable;
		}

		auto backupLowPowerMode = LL_ADC_GetLowPowerMode(adcHandle);
		auto backupDmaTransfer = LL_ADC_REG_GetDMATransfer(adcHandle);

		LL_ADC_SetLowPowerMode(adcHandle, LL_ADC_LP_MODE_NONE);
		LL_ADC_REG_SetDMATransfer(adcHandle, LL_ADC_REG_DMA_TRANSFER_NONE);

		uint32_t calibrationFactor = 0;
		uint32 calibrationIndex = 0;

		for (; calibrationIndex < 8; calibrationIndex++) {
			uint32 tickStart = System::GetTick32();

			LL_ADC_StartCalibration(adcHandle);

			while (LL_ADC_IsCalibrationOnGoing(adcHandle) != 0UL) {
				if (Ticks::Exceeded(System::GetTick32(), tickStart, timeout)) {

					LL_ADC_SetLowPowerMode(adcHandle, backupLowPowerMode);
					LL_ADC_REG_SetDMATransfer(adcHandle, backupDmaTransfer);
					state = ResultStatus::ready;

					return ResultStatus::timeout;
				}
			}

			calibrationFactor += LL_ADC_GetCalibrationFactor(adcHandle);
		}


		// Compute average
		calibrationFactor /= calibrationIndex;

		// Apply calibration factor
		LL_ADC_Enable(adcHandle);
		LL_ADC_SetCalibrationFactor(adcHandle, calibrationFactor);
		LL_ADC_Disable(adcHandle);

		uint32 tickStart = System::GetTick32();
		while (LL_ADC_IsEnabled(adcHandle)) {
			if (Ticks::Exceeded(System::GetTick32(), tickStart, timeout)) {

				if (LL_ADC_IsEnabled(adcHandle)) {
					LL_ADC_SetLowPowerMode(adcHandle, backupLowPowerMode);
					LL_ADC_REG_SetDMATransfer(adcHandle, backupDmaTransfer);
					state = ResultStatus::ready;

					return ResultStatus::timeout;
				}
			}
		}


		LL_ADC_SetLowPowerMode(adcHandle, backupLowPowerMode);
		LL_ADC_REG_SetDMATransfer(adcHandle, backupDmaTransfer);

		state = ResultStatus::ready;

		return ResultStatus::ok;
	}





	// Turns the ADC off. Every transfer and interrupt is ended first through AbortAll(), then LL_ADC_DeInit() disables the instance
	// and resets its own registers. It touches no other instance: the G0 has one ADC, and its RCC reset is not used. The common
	// registers (the prescaler, the temperature sensor and VREFINT enables) and the clock stay as they are.
	virtual ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if(status != ResultStatus::ok) {
			return status;
		}

		AbortAll();

		if(LL_ADC_DeInit(adcHandle) != ErrorStatus::SUCCESS) {
			return ResultStatus::error;
		}

		dataNeed = 0;
		dataCounter = 0;
		dataPointer = nullptr;
		dataPointerOriginal = nullptr;
		lastData = 0;

		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}


protected:
	inline void EndSamplingInterrupt() {
		if (!LL_ADC_IsActiveFlag_EOSMP(adcHandle) || !LL_ADC_IsEnabledIT_EOSMP(adcHandle)) {
			return;
		}

		CallInterrupt(Irq::Sampling, 0);

		LL_ADC_ClearFlag_EOSMP(adcHandle);
	}





	inline void ConversionInterrupt() {
		if (
			(!LL_ADC_IsActiveFlag_EOC(adcHandle) || !LL_ADC_IsEnabledIT_EOC(adcHandle)) &&
			(!LL_ADC_IsActiveFlag_EOS(adcHandle) || !LL_ADC_IsEnabledIT_EOS(adcHandle))
		) {
			return;
		}

		lastData = ReadConversionData();

		switch (GetResolutionByte()) {
			case 1: *(uint8*)dataPointer = static_cast<uint8>(lastData);  break;
			case 2: *(uint16*)dataPointer = static_cast<uint16>(lastData); break;
			default: SystemAbort();
		}
		dataPointer += GetResolutionByte();

		if (++dataCounter < dataNeed) {
			LL_ADC_ClearFlag_EOC(adcHandle);
			LL_ADC_ClearFlag_EOS(adcHandle);
			return;
		}

		if (regularParameters.continuousMode == ContinuousMode::Single) {
			// With a software trigger the hardware has cleared ADSTART at the end of the sequence, so a group still running is a fault. With a
			// hardware trigger ADSTART stays set (RM0444 section 15.3.12), which is not a fault.
			if (LL_ADC_REG_IsTriggerSourceSWStart(adcHandle) && LL_ADC_REG_IsConversionOngoing(adcHandle)) {
				CallError(Error::AdcConfig);
			}

			LL_ADC_DisableIT_EOC(adcHandle);
			LL_ADC_DisableIT_EOS(adcHandle);
			LL_ADC_DisableIT_OVR(adcHandle);
			dataNeed = 0;

			// The read is over. A hardware trigger left ADSTART set, so the group is stopped here (ADSTP). This is interrupt context: the stop
			// is not waited for.
			RequestRegularStop();
		}

		dataCounter = 0;
		dataPointer = dataPointerOriginal;
		state = ResultStatus::ready;

		CallInterrupt(Irq::Conversion);

		LL_ADC_ClearFlag_EOC(adcHandle);
		LL_ADC_ClearFlag_EOS(adcHandle);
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

		CallError(Error::Overrun);

		LL_ADC_ClearFlag_OVR(adcHandle);
	}





	inline void ConfigurationReady() {
		if (!LL_ADC_IsActiveFlag_CCRDY(adcHandle) || !LL_ADC_IsEnabledIT_CCRDY(adcHandle)) {
			return;
		}
		CallInterrupt(Irq::ConfigReady);

		LL_ADC_ClearFlag_CCRDY(adcHandle);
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
			.Clock = LL_ADC_CLOCK_SYNC_PCLK_DIV2,
			.Resolution = CastResolution(),
			.DataAlignment = CastDataAlignment(),
			.LowPowerMode = LL_ADC_LP_MODE_NONE
		};

		if(LL_ADC_Init(adcHandle, &initDef) != ErrorStatus::SUCCESS) {
			return ResultStatus::error;
		}

		LL_ADC_REG_SetSequencerConfigurable(adcHandle, LL_ADC_REG_SEQ_CONFIGURABLE);

		// Poll for ADC channel configuration ready
		while (LL_ADC_IsActiveFlag_CCRDY(adcHandle) == 0);

		// Clear flag ADC channel configuration ready
		LL_ADC_ClearFlag_CCRDY(adcHandle);



		LL_ADC_CommonInitTypeDef initCommon = {
			.CommonClock = LL_ADC_CLOCK_SYNC_PCLK_DIV4, // TODO: CommonClock!
		};
		if(LL_ADC_CommonInit(__LL_ADC_COMMON_INSTANCE(adcHandle), &initCommon) != ErrorStatus::SUCCESS) {
			return ResultStatus::error;
		}



		LL_ADC_SetOverSamplingScope(adcHandle, LL_ADC_OVS_DISABLE);
		LL_ADC_SetTriggerFrequencyMode(adcHandle, LL_ADC_CLOCK_FREQ_MODE_HIGH);
		LL_ADC_SetSamplingTimeCommonChannels(adcHandle, LL_ADC_SAMPLINGTIME_COMMON_1, LL_ADC_SAMPLINGTIME_1CYCLE_5); // TODO: LL_ADC_SetSamplingTimeCommonChannels
		LL_ADC_SetSamplingTimeCommonChannels(adcHandle, LL_ADC_SAMPLINGTIME_COMMON_2, LL_ADC_SAMPLINGTIME_1CYCLE_5);
		LL_ADC_DisableIT_EOC(adcHandle);
		LL_ADC_DisableIT_EOS(adcHandle);



		LL_ADC_EnableInternalRegulator(adcHandle);
		System::DelayUs(LL_ADC_DELAY_INTERNAL_REGUL_STAB_US);


		return AfterInitialization();
	}





	// CFGR1 is programmed only while ADEN = 0 (RM0444 section 15.12.4), so the write sits in a window: a running ADC is disabled for it and
	// enabled again after it. The calibration is kept when the ADC is disabled (section 15.3.3). A running group is refused earlier.
	virtual ResultStatus RegularInitialization(uint8 rankLength) override {
		RestrictedWindow window;
		ResultStatus windowStatus = BeginRestrictedWindow(true, false, window);
		if (windowStatus != ResultStatus::ok) {
			return windowStatus;
		}

		LL_ADC_REG_InitTypeDef init = {
			.TriggerSource = regularParameters.triggerSource.Get(),
			.SequencerLength = CastSequencerLength(rankLength), // rankLength
			.SequencerDiscont = LL_ADC_REG_SEQ_DISCONT_DISABLE,
			.ContinuousMode = CastContinuousMode(regularParameters.continuousMode),
			.DMATransfer = LL_ADC_REG_DMA_TRANSFER_NONE,
			.Overrun = LL_ADC_REG_OVR_DATA_PRESERVED
		};
		ResultStatus status = ResultStatus::ok;
		if(LL_ADC_REG_Init(adcHandle, &init) != ErrorStatus::SUCCESS) {
			status = ResultStatus::error;
		}

		// An external trigger needs its edge in EXTEN. The conversion then starts with ADSTART at that edge (RM0444 15.3.12).
		if (status == ResultStatus::ok && regularParameters.triggerSource.Get() != LL_ADC_REG_TRIG_SOFTWARE) {
			LL_ADC_REG_SetTriggerEdge(adcHandle, LL_ADC_REG_TRIG_EXT_RISING);
		}

		ResultStatus endStatus = EndRestrictedWindow(window);
		if (status != ResultStatus::ok) {
			return status;
		}
		if (endStatus != ResultStatus::ok) {
			return endStatus;
		}

		// The rank count decides whether a stop of the regular group is allowed while a watchdog is written (BeginRestrictedWindow).
		regularRankLength = rankLength;
		return ResultStatus::ok;
	}





	// The G0 ADC has no injected group: RM0444 Rev 6, section 15, lists only the regular sequencer.
	virtual ResultStatus InjectedInitialization(uint8) override {
		return ResultStatus::notSupported;
	}





	virtual ResultStatus ReadByteArray(uint8* buffer, uint16 size) override {
		if (state != ResultStatus::ready) {
			return ResultStatus::busy;
		}

		// A group left running is stopped and waited for before a new one starts: ADSTART and ADSTP are clear first (RM0444 section 15.3.14).
		if (StopRegularConversion() != ResultStatus::ok) {
			return ResultStatus::timeout;
		}

		// A one-shot DMA request freezes ADC_DR once its transfer completes (RM0444 section 15.5.5), so a synchronous read clears the
		// request first. The bits are cleared through WriteConfigurationRegisterBits (section 15.12.4), and the read does not restore them.
		ResultStatus requestStatus = WriteConfigurationRegisterBits(dmaRequestMask, LL_ADC_REG_DMA_TRANSFER_NONE);
		if (requestStatus != ResultStatus::ok) {
			return requestStatus;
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
				default: SystemAbort();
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

		// The read is over. With a hardware trigger, or in continuous mode, ADSTART stays set after the last conversion (RM0444 section 15.3.12),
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

		// A refused DMA is refused before the ADC is touched: nothing is enabled, started or written.
		uint32 request = LL_ADC_REG_DMA_TRANSFER_NONE;
#if defined(VHAL_STM32_G0_DMA)
		if (dma != nullptr) {
			ResultStatus dmaCheck = CheckDma();
			if (dmaCheck != ResultStatus::ok) {
				return dmaCheck;
			}
			// The request mode follows the DMA's circular mode, not the ADC's continuous mode (RM0444 section 15.5.5).
			request = dma->GetParameters().circularMode ? LL_ADC_REG_DMA_TRANSFER_UNLIMITED : LL_ADC_REG_DMA_TRANSFER_LIMITED;
		}
#endif

		// A group left running is stopped and waited for before a new one starts: ADSTART and ADSTP are clear first (RM0444 section 15.3.14).
		if (StopRegularConversion() != ResultStatus::ok) {
			return ResultStatus::timeout;
		}

		// The request is set for a DMA read and cleared otherwise, through WriteConfigurationRegisterBits (RM0444 section 15.12.4).
		ResultStatus requestStatus = WriteConfigurationRegisterBits(dmaRequestMask, request);
		if (requestStatus != ResultStatus::ok) {
			return requestStatus;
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
		dataPointerOriginal = buffer;


		LL_ADC_ClearFlag_EOC(adcHandle);
		LL_ADC_ClearFlag_EOS(adcHandle);
		LL_ADC_ClearFlag_OVR(adcHandle);

#if defined(VHAL_STM32_G0_DMA)
		// DMA path
		if (dma != nullptr) {
			// The count is in bytes. The DMA divides it by its item width, which CheckDma() has matched to the resolution,
			// so a 6 or 8-bit conversion fills one byte per sample.
			uint32 adcDataAddr = LL_ADC_DMA_GetRegAddr(adcHandle, LL_ADC_DMA_REG_REGULAR_DATA);
			ResultStatus dmaStatus = dma->Start(reinterpret_cast<const uint8*>(static_cast<std::uintptr_t>(adcDataAddr)), buffer, dataNeed * GetResolutionByte());
			if (dmaStatus != ResultStatus::ok) {
				state = ResultStatus::ready;
				return dmaStatus;
			}

			// An overrun is reported in DMA mode too, the same as in the interrupt mode below.
			LL_ADC_EnableIT_OVR(adcHandle);

			// ADSTART is set for both sources: an external trigger is armed by it and starts the conversion at its edge (RM0444 15.3.12).
			LL_ADC_REG_StartConversion(adcHandle);

			return ResultStatus::ok;
		}
#endif

		LL_ADC_EnableIT_EOC(adcHandle);
		// LL_ADC_EnableIT_EOS(adcHandle); // // sequence conversions
		LL_ADC_EnableIT_OVR(adcHandle);


		// ADSTART is set for both sources: an external trigger is armed by it and starts the conversion at its edge (RM0444 15.3.12).
		LL_ADC_REG_StartConversion(adcHandle);

		return ResultStatus::ok;
	}



	// The G0 ADC has no injected group in hardware (RM0444 Rev 6, section 15), so this is not a missing port.
	virtual Result<uint32> SetInjectedChannel(const InjecteChannel &, uint8) override {
		return { ResultStatus::notSupported };
	}



	virtual Result<uint32> SetRegularChannel(const RegularChannel &channel, uint8 rank) override {
		uint32 outSamplingTimeNs = 0;
		uint32 samplingTime = CastSamplingTime(channel.maxSamplingTimeNs, outSamplingTimeNs);

		LL_ADC_REG_SetSequencerRanks(adcHandle, CastRank(rank), CastChannel(channel.channel));
		//LL_ADC_SetChannelSamplingTime(adcHandle, CastChannel(channel.channel), samplingTime);

		// TODO: LL_ADC_SetSamplingTimeCommonChannels
		LL_ADC_SetSamplingTimeCommonChannels(adcHandle, LL_ADC_SAMPLINGTIME_COMMON_1, samplingTime);
		LL_ADC_SetChannelSamplingTime(adcHandle, CastChannel(channel.channel), LL_ADC_SAMPLINGTIME_COMMON_1);

		return Ok<uint32>(outSamplingTimeNs);
	}



private:
	// Busy while a regular conversion runs: CHSELR and SMPR need ADSTART = 0 (RM0444 sections 15.12.10 and 15.12.6). A read that ended with a
	// stop pending is waited for first. A running group is not stopped here, so nothing is written when busy is returned.
	ResultStatus CheckRegularGroup() {
		if (AwaitPendingStop() != ResultStatus::ok) {
			return ResultStatus::busy;
		}

		if (LL_ADC_REG_IsConversionOngoing(adcHandle)) {
			return ResultStatus::busy;
		}

		return ResultStatus::ok;
	}


	// Clears the enable of one watchdog, its channel selection, its interrupt and its flag. The bits go in one window (BeginRestrictedWindow),
	// which is opened only when one of them changes. A refused window returns its status and writes nothing.
	ResultStatus DisableWatchdogUnit(uint8 number) {
		bool enableChanges = false;
		bool runningChanges = false;
		if (number == 1) {
			enableChanges = BitsDiffer(adcHandle->CFGR1, watchdogOneMask, 0U);
			runningChanges = BitsDiffer(adcHandle->IER, ADC_IER_AWD1IE, 0U);
		} else if (number == 2) {
			enableChanges = BitsDiffer(adcHandle->AWD2CR, allChannelsMask, 0U);
			runningChanges = BitsDiffer(adcHandle->IER, ADC_IER_AWD2IE, 0U);
		} else {
			enableChanges = BitsDiffer(adcHandle->AWD3CR, allChannelsMask, 0U);
			runningChanges = BitsDiffer(adcHandle->IER, ADC_IER_AWD3IE, 0U);
		}

		RestrictedWindow window;
		ResultStatus windowStatus = BeginRestrictedWindow(enableChanges, runningChanges, window);
		if (windowStatus != ResultStatus::ok) {
			return windowStatus;
		}

		if (number == 1) {
			WriteRegisterBits(adcHandle->CFGR1, watchdogOneMask, 0U);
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
		return EndRestrictedWindow(window);
	}



	// Writes the bits of CFGR1 that the mask selects. The software may program CFGR1 only while ADEN is cleared (RM0444 section 15.12.4),
	// so with the ADC enabled the write follows the RM0444 procedures: a running regular group is stopped (ADSTP, then ADSTART is
	// cleared, section 15.3.14), the ADC is disabled (ADDIS, then ADEN is cleared, section 15.3.4), the bits are written, and the ADC is
	// enabled again with the stabilization delay the port uses. groupStopped reports whether a running group was stopped, so the caller
	// can start it again. The state is not changed here. Nothing is written when the bits already have the wanted value. Each wait is
	// bounded and returns timeout.
	ResultStatus WriteConfigurationRegisterBits(uint32 mask, uint32 bits, bool &groupStopped) {
		return WriteDisabledRegisterBits(adcHandle->CFGR1, mask, bits, groupStopped);
	}



	// The same write for any register that RM0444 allows only while ADEN = 0: CFGR1 (section 15.12.4), AWD2CR and AWD3CR (sections
	// 15.12.13 and 15.12.14). groupStopped is set as soon as the stop of a running group is issued, so a stop that does not finish
	// still reports that the group was stopped.
	template<typename Register>
	ResultStatus WriteDisabledRegisterBits(Register &reg, uint32 mask, uint32 bits, bool &groupStopped) {
		groupStopped = false;
		if ((reg & mask) == bits) {
			return ResultStatus::ok;
		}

		if (!LL_ADC_IsEnabled(adcHandle)) {
			reg = (reg & ~mask) | bits;
			return ResultStatus::ok;
		}

		// A stop that a read end left pending is waited for and not issued again: the read has already ended.
		if (AwaitPendingStop() != ResultStatus::ok) {
			return ResultStatus::timeout;
		}

		if (LL_ADC_REG_IsConversionOngoing(adcHandle)) {
			groupStopped = true;
			if (StopRegularConversion() != ResultStatus::ok) {
				return ResultStatus::timeout;
			}
		}

		LL_ADC_Disable(adcHandle);
		uint32 disableStart = System::GetTick32();
		while (LL_ADC_IsEnabled(adcHandle)) {
			if (Ticks::Exceeded(System::GetTick32(), disableStart, timeout)) {
				return ResultStatus::timeout;
			}
		}

		reg = (reg & ~mask) | bits;

		LL_ADC_Enable(adcHandle);
		System::DelayUs(stabilizationTime);
		if (!LL_ADC_IsEnabled(adcHandle)) {
			return ResultStatus::notAvailable;
		}
		return ResultStatus::ok;
	}



	// True when the bits that the mask selects differ from the wanted bits.
	template<typename Register>
	static bool BitsDiffer(const Register &reg, uint32 mask, uint32 bits) {
		return (reg & mask) != (bits & mask);
	}



	// Writes the bits that the mask selects and keeps the others. It is used inside a window, or for a register that needs no window.
	template<typename Register>
	static void WriteRegisterBits(Register &reg, uint32 mask, uint32 bits) {
		reg = (reg & ~mask) | (bits & mask);
	}



	// The state of one stop window. A call that changes no restricted bit opens no window. A call that changes a CFGR1, AWD2CR or AWD3CR
	// bit (ADEN = 0, RM0444 sections 15.12.4, 15.12.13 and 15.12.14) disables the ADC, so a running group is stopped first. A call that
	// changes only the interrupt enable of IER (ADSTART = 0, section 15.12.2) stops a running group, and does not disable the ADC.
	struct RestrictedWindow {
		bool regularStopped = false;
		bool disabled = false;
	};



	// Sets ADSTP on a regular conversion that runs and has no stop pending. ADSTP is effective only while ADSTART = 1 (RM0444 section 15.12.4),
	// and a pending ADSTP is not set again. It does not wait, so the interrupt may call it.
	void RequestRegularStop() {
		if (LL_ADC_REG_IsConversionOngoing(adcHandle) && !LL_ADC_REG_IsStopConversionOngoing(adcHandle)) {
			LL_ADC_REG_StopConversion(adcHandle);
		}
	}


	// Waits, within the timeout, until ADSTART and ADSTP are both clear: the hardware clears them when a stop is done (RM0444 section 15.3.14).
	// It waits for nothing else, so a group that runs with no stop pending must be stopped by the caller first. Thread context only.
	ResultStatus AwaitRegularIdle() {
		uint32 tickStart = System::GetTick32();
		while (LL_ADC_REG_IsConversionOngoing(adcHandle) || LL_ADC_REG_IsStopConversionOngoing(adcHandle)) {
			if (Ticks::Exceeded(System::GetTick32(), tickStart, timeout)) {
				return ResultStatus::timeout;
			}
		}

		return ResultStatus::ok;
	}


	// Waits for a stop that a read end left pending. It does not issue the stop again, and it restarts nothing: the read has already ended.
	ResultStatus AwaitPendingStop() {
		if (!LL_ADC_REG_IsStopConversionOngoing(adcHandle)) {
			return ResultStatus::ok;
		}

		return AwaitRegularIdle();
	}


	// Stops a running regular conversion and waits within the timeout until it is idle. A stop already pending is waited for, not issued again.
	// Thread context only: the wait reads the millisecond tick.
	ResultStatus StopRegularConversion() {
		RequestRegularStop();
		return AwaitRegularIdle();
	}


	// Opens the window of the restricted watchdog writes. When the ADC is disabled, nothing runs and nothing is stopped. A regular conversion
	// of more than one rank is refused with busy, and nothing is written: a stop resets the scan sequence (RM0444 section 15.3.14), so the
	// data would be misaligned after the restart. A regular conversion of one rank is stopped (ADSTP, section 15.3.14), and its one
	// conversion in the gap is lost. The ADC is disabled (ADDIS, section 15.3.4) only for ADEN = 0 writes. A stop or a disable that does
	// not finish returns timeout, and nothing is written.
	ResultStatus BeginRestrictedWindow(bool enableChanges, bool runningChanges, RestrictedWindow &window) {
		window.regularStopped = false;
		window.disabled = false;
		if (!enableChanges && !runningChanges) {
			return ResultStatus::ok;
		}

		if (!LL_ADC_IsEnabled(adcHandle)) {
			return ResultStatus::ok;
		}

		// A stop that a read end left pending is waited for first. The group is then idle, so only a group this window stops is restarted.
		if (AwaitPendingStop() != ResultStatus::ok) {
			return ResultStatus::timeout;
		}

		if (regularRankLength > 1 && LL_ADC_REG_IsConversionOngoing(adcHandle)) {
			return ResultStatus::busy;
		}

		if (LL_ADC_REG_IsConversionOngoing(adcHandle)) {
			window.regularStopped = true;
			if (StopRegularConversion() != ResultStatus::ok) {
				state = ResultStatus::ready;
				return ResultStatus::timeout;
			}
		}

		if (!enableChanges) {
			return ResultStatus::ok;
		}

		LL_ADC_Disable(adcHandle);
		window.disabled = true;
		uint32 disableStart = System::GetTick32();
		while (LL_ADC_IsEnabled(adcHandle)) {
			if (Ticks::Exceeded(System::GetTick32(), disableStart, timeout)) {
				if (window.regularStopped) {
					state = ResultStatus::ready;
				}
				return ResultStatus::timeout;
			}
		}

		return ResultStatus::ok;
	}



	// Closes the window: the ADC is enabled again with the stabilization delay the port uses, if the window disabled it, and the group that the
	// window stopped is started again with ADSTART. The read keeps its state and its counters; the conversions during the gap are lost.
	ResultStatus EndRestrictedWindow(const RestrictedWindow &window) {
		if (window.disabled) {
			LL_ADC_Enable(adcHandle);
			System::DelayUs(stabilizationTime);
			if (!LL_ADC_IsEnabled(adcHandle)) {
				if (window.regularStopped) {
					state = ResultStatus::ready;
				}
				return ResultStatus::notAvailable;
			}
		}

		if (window.regularStopped) {
			LL_ADC_REG_StartConversion(adcHandle);
		}
		return ResultStatus::ok;
	}



	// The reads and AbortRegular write the request without resuming anything: a read starts its own conversion.
	ResultStatus WriteConfigurationRegisterBits(uint32 mask, uint32 bits) {
		bool groupStopped = false;
		return WriteConfigurationRegisterBits(mask, bits, groupStopped);
	}



#if defined(VHAL_STM32_G0_DMA)
	// The DMA must serve this ADC and move the regular data the way the ADC reads it. The G0 has one ADC, whose DMAMUX request is
	// ADC1 (RM0444 section 11.3, Table 55). The DMA moves peripheral to memory from the fixed data register address (section
	// 15.5.5), so its address mode is FixedToIncrementing. Its item is one sample: a byte at 6 and 8 bits, a halfword at 10 and
	// 12 bits. A byte read of the left-aligned register would take the wrong bits, so 6 and 8 bits with left alignment are
	// refused. Every refusal is invalidParameter.
	ResultStatus CheckDma() {
		if (adcHandle != ADC1) {
			return ResultStatus::invalidParameter;
		}

		if (GetResolutionByte() == 1 && parameters.dataAlignment == DataAlignment::Left) {
			return ResultStatus::invalidParameter;
		}

		if (dma->GetParameters().addressMode != ADMA::AddressMode::FixedToIncrementing) {
			return ResultStatus::invalidParameter;
		}

		ADMA::DataWidth width = (GetResolutionByte() == 1) ? ADMA::DataWidth::B8 : ADMA::DataWidth::B16;

		return dma->CheckPeripheral(
			ADMA::Peripheral::Adc1.Get(),
			ADMA::Direction::PeripheralToMemory,
			width
		);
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
				SystemAbort();
		}
		SystemAbort();
		return 0;
	}



	constexpr uint32 CastDataAlignment() const {
		switch (parameters.dataAlignment) {
			case DataAlignment::Right: return LL_ADC_DATA_ALIGN_RIGHT;
			case DataAlignment::Left: return LL_ADC_DATA_ALIGN_LEFT;
		}
		SystemAbort();
		return 0;
	}



	constexpr uint32 CastContinuousMode(ContinuousMode val) const {
		switch (val) {
			case ContinuousMode::Continuous: return LL_ADC_REG_CONV_CONTINUOUS;
			case ContinuousMode::Single: return LL_ADC_REG_CONV_SINGLE;
		}
		SystemAbort();
		return 0;
	}



	static constexpr uint32 sequencerLengthArray[] = {
		LL_ADC_REG_SEQ_SCAN_DISABLE,
		LL_ADC_REG_SEQ_SCAN_ENABLE_2RANKS,  LL_ADC_REG_SEQ_SCAN_ENABLE_3RANKS,
		LL_ADC_REG_SEQ_SCAN_ENABLE_4RANKS,  LL_ADC_REG_SEQ_SCAN_ENABLE_5RANKS,
		LL_ADC_REG_SEQ_SCAN_ENABLE_6RANKS,  LL_ADC_REG_SEQ_SCAN_ENABLE_7RANKS,
		LL_ADC_REG_SEQ_SCAN_ENABLE_8RANKS,
	};

	constexpr uint32 CastSequencerLength(uint8 val) const {
		SystemAssert(val <= 8 && val >= 1);
		return sequencerLengthArray[val - 1];
	}



	static constexpr uint32 rankArray[] = {
		LL_ADC_REG_RANK_1,  LL_ADC_REG_RANK_2,  LL_ADC_REG_RANK_3,  LL_ADC_REG_RANK_4,
		LL_ADC_REG_RANK_5,  LL_ADC_REG_RANK_6,  LL_ADC_REG_RANK_7,  LL_ADC_REG_RANK_8,
	};

	constexpr uint32 CastRank(uint8 val) const {
		SystemAssert(val <= 8 && val >= 1);
		return rankArray[val - 1];
	}



	static constexpr uint32 channelArray[] = {
		LL_ADC_CHANNEL_0, LL_ADC_CHANNEL_1,  LL_ADC_CHANNEL_2,  LL_ADC_CHANNEL_3,
		LL_ADC_CHANNEL_4, LL_ADC_CHANNEL_5,  LL_ADC_CHANNEL_6,  LL_ADC_CHANNEL_7,
		LL_ADC_CHANNEL_8, LL_ADC_CHANNEL_9,  LL_ADC_CHANNEL_10, LL_ADC_CHANNEL_11,
		LL_ADC_CHANNEL_12, LL_ADC_CHANNEL_13, LL_ADC_CHANNEL_14, LL_ADC_CHANNEL_15,
		LL_ADC_CHANNEL_16, LL_ADC_CHANNEL_17, LL_ADC_CHANNEL_18
	};

	constexpr uint32 CastChannel(uint8 val) const {
		SystemAssert(val <= 18 && val >= 0);
		return channelArray[val];
	}



	uint32 CastSamplingTime(uint32 maxSamplingTimeNs, uint32 &outSamplingTimeNs) {
		static const uint8 arraySize = 7;
		struct SamplingElement { uint32 reg; uint32 val; };
		static const SamplingElement samplingArray[arraySize] = {
			{ LL_ADC_SAMPLINGTIME_1CYCLE_5, 	1500   },
			{ LL_ADC_SAMPLINGTIME_3CYCLES_5,	3500   },
			{ LL_ADC_SAMPLINGTIME_7CYCLES_5, 	7500   },
			{ LL_ADC_SAMPLINGTIME_19CYCLES_5, 	19500  },
			{ LL_ADC_SAMPLINGTIME_39CYCLES_5, 	39500  },
			{ LL_ADC_SAMPLINGTIME_79CYCLES_5,	79500  },
			{ LL_ADC_SAMPLINGTIME_160CYCLES_5, 	160500 }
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





	ResultStatus DisableCorrect() {
		if (!LL_ADC_IsEnabled(adcHandle) || LL_ADC_IsDisableOngoing(adcHandle)) {
			return ResultStatus::ok;
		}

		if (LL_ADC_REG_IsConversionOngoing(adcHandle)) {
			return ResultStatus::error;
		}

		LL_ADC_Disable(adcHandle);
		LL_ADC_ClearFlag_EOSMP(adcHandle);
		LL_ADC_ClearFlag_ADRDY(adcHandle);

		uint32 tickStart = System::GetTick32();
		while (LL_ADC_IsEnabled(adcHandle)) {
			if (Ticks::Exceeded(System::GetTick32(), tickStart, timeout)) {

				// New check to avoid false timeout detection in case of preemption
				if (LL_ADC_IsEnabled(adcHandle)) {
					return ResultStatus::error;
				}
			}
		}

		return ResultStatus::ok;
	}
};
