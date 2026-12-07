#pragma once
#include <Adapter/ADCAdapter.h>
#include <Utilities/Data/ByteConverter.h>
#include <Utilities/Time/Ticks.h>
#include <cstdint>
#include <span>
#if defined(VHAL_STM32_F4_DMA)
	#include "DMAAdapterF4.h"
#endif


using AADC = class ADCAdapterF4;


#if defined(VHAL_STM32_F4_DMA)
class ADCAdapterF4: public ADCAdapter<ADC_TypeDef, ADMA> {
#else
class ADCAdapterF4: public ADCAdapter<ADC_TypeDef> {
#endif
protected:
	constexpr static uint32 stabilizationTime = 3;
	constexpr static uint32 tempSensorStabilizationTime = 3;

	constexpr static uint16 watchdogThresholdMax = 0xFFF;

	uint8 injectedChannels[4] = { 0, 0, 0, 0 };
	uint8 injectedLength = 0;


public:
	struct TriggerSource {
		static inline constexpr TriggerSourceOption Software         { LL_ADC_REG_TRIG_SOFTWARE };
		static inline constexpr TriggerSourceOption Timer1Channel1   { LL_ADC_REG_TRIG_EXT_TIM1_CH1 };
		static inline constexpr TriggerSourceOption Timer1Channel2   { LL_ADC_REG_TRIG_EXT_TIM1_CH2 };
		static inline constexpr TriggerSourceOption Timer1Channel3   { LL_ADC_REG_TRIG_EXT_TIM1_CH3 };
		static inline constexpr TriggerSourceOption Timer2Channel2   { LL_ADC_REG_TRIG_EXT_TIM2_CH2 };
		static inline constexpr TriggerSourceOption Timer2Channel3   { LL_ADC_REG_TRIG_EXT_TIM2_CH3 };
		static inline constexpr TriggerSourceOption Timer2Channel4   { LL_ADC_REG_TRIG_EXT_TIM2_CH4 };
		static inline constexpr TriggerSourceOption Timer2Trigger    { LL_ADC_REG_TRIG_EXT_TIM2_TRGO };
		static inline constexpr TriggerSourceOption Timer3Channel1   { LL_ADC_REG_TRIG_EXT_TIM3_CH1 };
		static inline constexpr TriggerSourceOption Timer3Trigger    { LL_ADC_REG_TRIG_EXT_TIM3_TRGO };
		static inline constexpr TriggerSourceOption Timer4Channel4   { LL_ADC_REG_TRIG_EXT_TIM4_CH4 };
		static inline constexpr TriggerSourceOption Timer5Channel1   { LL_ADC_REG_TRIG_EXT_TIM5_CH1 };
		static inline constexpr TriggerSourceOption Timer5Channel2   { LL_ADC_REG_TRIG_EXT_TIM5_CH2 };
		static inline constexpr TriggerSourceOption Timer5Channel3   { LL_ADC_REG_TRIG_EXT_TIM5_CH3 };
		static inline constexpr TriggerSourceOption Timer8Channel1   { LL_ADC_REG_TRIG_EXT_TIM8_CH1 };
		static inline constexpr TriggerSourceOption Timer8Trigger    { LL_ADC_REG_TRIG_EXT_TIM8_TRGO };
		static inline constexpr TriggerSourceOption InterruptLine11  { LL_ADC_REG_TRIG_EXT_EXTI_LINE11 };
	};



public:
	ADCAdapterF4() = default;
	ADCAdapterF4(ADC_TypeDef *adc):ADCAdapter(adc) { }
	virtual ~ADCAdapterF4() {
		if(peripheryState == PeripheryState::initialized) {
			Deinitialization();
		}
	}


#if defined(VHAL_STM32_F4_DMA)
	// The DMA of the regular group. Its transfer-complete handler ends the read as the end of the sequence does in the interrupt
	// path. A normal transfer is complete at its last request, and with DDS cleared no request follows it, which avoids an overrun
	// (RM0090 13.8.1). The overrun interrupt is turned off there, as the interrupt path does at the end of a single read. A circular
	// transfer keeps the interrupt, since its buffer must be kept up with. A DMA error ends the read with Overrun: the data did not
	// reach memory.
	virtual void SetDMA(ADMA *dmaAdapter) override {
		dma = dmaAdapter;
		if (dma != nullptr) {
			dma->SetOnTransferComplete([this]() {
				if (!dma->GetParameters().circularMode) {
					LL_ADC_DisableIT_OVR(adcHandle);
					DisarmExternalRegularTrigger();
				}
				state = ResultStatus::ready;
				CallInterrupt(Irq::Conversion);
			});
			dma->SetOnError([this]() {
				DisarmExternalRegularTrigger();
				state = ResultStatus::ready;
				CallError(Error::Overrun);
			});
		}
	}
#endif


	virtual inline void IrqHandler() override {
		ConversionInterrupt();
		InjectedInterrupt();
		WatchDogInterrupt();
		ErrorInterrupt();
	}


	virtual void AbortRegular() override {
#if defined(VHAL_STM32_F4_DMA)
		if (dma != nullptr) {
			dma->Stop();
			adcHandle->CR2 &= ~ADC_CR2_DMA;
		}
#endif
		adcHandle->CR2 &= ~ADC_CR2_EXTEN;
		LL_ADC_DisableIT_EOCS(adcHandle);
		LL_ADC_DisableIT_OVR(adcHandle);
		state = ResultStatus::ready;
	}


	virtual void AbortInjected() override {
		LL_ADC_DisableIT_JEOS(adcHandle);
		LL_ADC_ClearFlag_JEOS(adcHandle);
		LL_ADC_DisableIT_OVR(adcHandle);
		state = ResultStatus::ready;
	}


	// The state belongs to the regular read, so a watchdog abort leaves it alone (AbortAll ends the read through AbortRegular).
	virtual void AbortWatchDog() override {
		DisableWatchdogUnit();
	}


	// The F4 has no end-of-sampling flag or interrupt: RM0383 section 11.12.1 lists the ADC_SR bits, and Table 44 lists the
	// interrupts, and neither has one. So the sampling event is refused.
	virtual ResultStatus SetSamplingEvent(bool) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return ResultStatus::notSupported;
	}


	virtual void AbortSampling() override { }

	virtual void AbortConfigurationReady() override { }


	virtual ResultStatus Calibration() override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return ResultStatus::notSupported;
	}




	// The analog watchdog 1 (RM0383 section 11.3.7). The thresholds are 12 bits, compared before the alignment, so the resolution
	// does not change them. CR1 AWDSGL selects one channel (AWDCH) or all regular channels (Table 40), AWDEN enables the watchdog,
	// and AWDIE enables its interrupt.
	// The F4 compares the converted value before alignment, so the thresholds are at the current resolution (RM0383 11.3.7).
	// HTR and LTR hold 12 bits (RM0383 11.12.7), so a resolution above 12 bits cannot be held and is refused.
	virtual ResultStatus SetWatchdog(const WatchdogParameters &val) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (val.number != 1) {
			return ResultStatus::invalidParameter;
		}

		uint16 low = 0;
		uint16 high = 0;
		if (ConvertWatchdogThresholds(val, static_cast<uint8>(parameters.resolution), low, high) != ResultStatus::ok) {
			return ResultStatus::invalidParameter;
		}

		if (high > watchdogThresholdMax) {
			return ResultStatus::invalidParameter;
		}

		if (!val.allChannels && val.channel > 18) {
			return ResultStatus::invalidParameter;
		}

		adcHandle->HTR = high;
		adcHandle->LTR = low;

		uint32 cr1 = adcHandle->CR1 & ~(ADC_CR1_AWDEN | ADC_CR1_AWDSGL | ADC_CR1_AWDCH);
		cr1 |= ADC_CR1_AWDEN;
		if (!val.allChannels) {
			cr1 |= ADC_CR1_AWDSGL | static_cast<uint32>(val.channel);
		}
		adcHandle->CR1 = cr1;

		LL_ADC_ClearFlag_AWD1(adcHandle);
		LL_ADC_EnableIT_AWD1(adcHandle);

		return ResultStatus::ok;
	}




	virtual ResultStatus DisableWatchdog(uint8 number) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (number != 1) {
			return ResultStatus::invalidParameter;
		}

		DisableWatchdogUnit();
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

		return Ok<uint16>(static_cast<uint16>(LL_ADC_INJ_ReadConversionData12(adcHandle, injectedRankArray[rank - 1])));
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



	// Turns the ADC instance off and resets its registers, in the order of LL_ADC_DeInit (stm32f4xx_ll_adc.c, the function that
	// resets one instance). The regular and injected groups end first, through the Abort functions, and the instance is disabled
	// with both triggers set to software, so no external event starts a conversion while it stops. LL_ADC_DeInit also clears
	// CCR, which holds TSVREFE and ADCPRE for every ADC instance. This port never calls LL_ADC_DeInit and never writes CCR: the
	// common registers stay as they are, for the other instances. The cached state is reset to that of a fresh adapter.
	virtual ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if(status != ResultStatus::ok) {
			return status;
		}

		AbortAll();

		if(LL_ADC_IsEnabled(adcHandle)) {
			LL_ADC_REG_SetTriggerSource(adcHandle, LL_ADC_REG_TRIG_SOFTWARE);
			LL_ADC_INJ_SetTriggerSource(adcHandle, LL_ADC_INJ_TRIG_SOFTWARE);
			LL_ADC_Disable(adcHandle);
		}

		adcHandle->SR &= ~(ADC_SR_STRT | ADC_SR_JSTRT | ADC_SR_EOC | ADC_SR_OVR | ADC_SR_JEOC | ADC_SR_AWD);

		adcHandle->CR1 &= ~(ADC_CR1_OVRIE | ADC_CR1_RES | ADC_CR1_AWDEN | ADC_CR1_JAWDEN | ADC_CR1_DISCNUM | ADC_CR1_JDISCEN
			| ADC_CR1_DISCEN | ADC_CR1_JAUTO | ADC_CR1_AWDSGL | ADC_CR1_SCAN | ADC_CR1_JEOCIE | ADC_CR1_AWDIE | ADC_CR1_EOCIE
			| ADC_CR1_AWDCH);

		adcHandle->CR2 &= ~(ADC_CR2_SWSTART | ADC_CR2_EXTEN | ADC_CR2_EXTSEL | ADC_CR2_JSWSTART | ADC_CR2_JEXTEN | ADC_CR2_JEXTSEL
			| ADC_CR2_ALIGN | ADC_CR2_EOCS | ADC_CR2_DDS | ADC_CR2_DMA | ADC_CR2_CONT | ADC_CR2_ADON);

		adcHandle->SMPR1 &= ~(ADC_SMPR1_SMP18 | ADC_SMPR1_SMP17 | ADC_SMPR1_SMP16 | ADC_SMPR1_SMP15 | ADC_SMPR1_SMP14
			| ADC_SMPR1_SMP13 | ADC_SMPR1_SMP12 | ADC_SMPR1_SMP11 | ADC_SMPR1_SMP10);
		adcHandle->SMPR2 &= ~(ADC_SMPR2_SMP9 | ADC_SMPR2_SMP8 | ADC_SMPR2_SMP7 | ADC_SMPR2_SMP6 | ADC_SMPR2_SMP5 | ADC_SMPR2_SMP4
			| ADC_SMPR2_SMP3 | ADC_SMPR2_SMP2 | ADC_SMPR2_SMP1 | ADC_SMPR2_SMP0);

		adcHandle->JOFR1 &= ~ADC_JOFR1_JOFFSET1;
		adcHandle->JOFR2 &= ~ADC_JOFR2_JOFFSET2;
		adcHandle->JOFR3 &= ~ADC_JOFR3_JOFFSET3;
		adcHandle->JOFR4 &= ~ADC_JOFR4_JOFFSET4;

		adcHandle->HTR |= ADC_HTR_HT;
		adcHandle->LTR &= ~ADC_LTR_LT;

		adcHandle->SQR1 &= ~(ADC_SQR1_L | ADC_SQR1_SQ16 | ADC_SQR1_SQ15 | ADC_SQR1_SQ14 | ADC_SQR1_SQ13);
		adcHandle->SQR2 &= ~(ADC_SQR2_SQ12 | ADC_SQR2_SQ11 | ADC_SQR2_SQ10 | ADC_SQR2_SQ9 | ADC_SQR2_SQ8 | ADC_SQR2_SQ7);
		adcHandle->SQR3 &= ~(ADC_SQR3_SQ6 | ADC_SQR3_SQ5 | ADC_SQR3_SQ4 | ADC_SQR3_SQ3 | ADC_SQR3_SQ2 | ADC_SQR3_SQ1);
		adcHandle->JSQR &= ~(ADC_JSQR_JL | ADC_JSQR_JSQ4 | ADC_JSQR_JSQ3 | ADC_JSQR_JSQ2 | ADC_JSQR_JSQ1);

		injectedLength = 0;
		for (uint8 i = 0; i < 4; i++) {
			injectedChannels[i] = 0;
		}

		state = ResultStatus::ready;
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
		if (!LL_ADC_IsActiveFlag_EOCS(adcHandle) || !LL_ADC_IsEnabledIT_EOCS(adcHandle)) {
			return;
		}
		LL_ADC_ClearFlag_EOCS(adcHandle);

		lastData = ReadConversionData();

		uint8 bytes = GetResolutionByte();
		ByteConverter::Put<ByteOrder::little>(dataPointer, 0, lastData, bytes);
		dataPointer += bytes;

		if (++dataCounter < dataNeed) {
			return;
		}

		if (regularParameters.continuousMode == ContinuousMode::Single) {
			LL_ADC_DisableIT_EOCS(adcHandle);
			LL_ADC_DisableIT_OVR(adcHandle);
			DisarmExternalRegularTrigger();
			dataNeed = 0;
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





	inline void WatchDogInterrupt() {
		if (!LL_ADC_IsActiveFlag_AWD1(adcHandle) || !LL_ADC_IsEnabledIT_AWD1(adcHandle)) {
			return;
		}
		LL_ADC_ClearFlag_AWD1(adcHandle);

		state = ResultStatus::ready;

		CallInterrupt(Irq::Watchdog, 1);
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
			.SequencersScanMode = CastSequencersScanMode()
		};

		if(LL_ADC_Init(adcHandle, &initDef) != ErrorStatus::SUCCESS) {
			return ResultStatus::error;
		}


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


		return AfterInitialization();
	}





	virtual ResultStatus RegularInitialization(uint8 rankLength) override {
		LL_ADC_REG_InitTypeDef init = {
			.TriggerSource = regularParameters.triggerSource.Get(),
			.SequencerLength = CastSequencerLength(rankLength),
			.SequencerDiscont = LL_ADC_REG_SEQ_DISCONT_DISABLE,
			.ContinuousMode = CastContinuousMode(regularParameters.continuousMode),
			.DMATransfer = LL_ADC_REG_DMA_TRANSFER_NONE
		};
		if(LL_ADC_REG_Init(adcHandle, &init) != ErrorStatus::SUCCESS) {
			return ResultStatus::error;
		}

		LL_ADC_REG_SetFlagEndOfConversion(adcHandle, LL_ADC_REG_FLAG_EOC_UNITARY_CONV);

		return ResultStatus::ok;
	}





	// Writes the injected sequence. JL holds the length minus one, and the channels fill the last slots of JSQ (RM0383
	// section 11.12.12): a group of n channels takes the slots 4 - n + 1 to 4.
	virtual ResultStatus InjectedInitialization(uint8 rankLength) override {
		if (rankLength < 1 || rankLength > 4) {
			return ResultStatus::invalidParameter;
		}

		LL_ADC_INJ_SetTriggerSource(adcHandle, injectedParameters.triggerSource.Get());
		LL_ADC_INJ_SetSequencerLength(adcHandle, injectedLengthArray[rankLength - 1]);

		for (uint8 i = 0; i < rankLength; i++) {
			LL_ADC_INJ_SetSequencerRanks(adcHandle, injectedRankArray[4 - rankLength + i], CastChannel(injectedChannels[i]));
		}

		injectedLength = rankLength;
		return ResultStatus::ok;
	}





	// Blocking single read. With a software trigger it starts one conversion, and with an external trigger it waits for the
	// trigger. Each end of conversion is waited for with the adapter timeout.
	// Each result takes the resolution's byte count, low byte first, so a read of size bytes gets size / bytes results.
	// Results past the length of the regular sequence never come, and the read then ends with timeout.
	virtual ResultStatus ReadByteArray(uint8 *buffer, uint16 size) override {
		if (state != ResultStatus::ready) {
			return ResultStatus::busy;
		}

		if (!LL_ADC_IsEnabled(adcHandle)) {
			LL_ADC_Enable(adcHandle);
			System::DelayUs(stabilizationTime);
		}

		if (!LL_ADC_IsEnabled(adcHandle)) {
			return ResultStatus::notAvailable;
		}

		uint8 bytes = GetResolutionByte();
		uint16 count = static_cast<uint16>(size / bytes);
		if (count == 0) {
			return ResultStatus::invalidParameter;
		}

		state = ResultStatus::busy;

		// The end-of-conversion interrupt stays off, so the handler does not take the flag this read polls.
		LL_ADC_DisableIT_EOCS(adcHandle);
		LL_ADC_ClearFlag_EOCS(adcHandle);

		if (IsRegularSoftwareTrigger()) {
			LL_ADC_REG_StartConversionSWStart(adcHandle);
		}
		ArmExternalRegularTrigger();

		ResultStatus status = ResultStatus::ok;

		for (uint16 i = 0; i < count && status == ResultStatus::ok; i++) {
			uint32 tickStart = System::GetTick32();

			while (!LL_ADC_IsActiveFlag_EOCS(adcHandle)) {
				if (Ticks::Exceeded(System::GetTick32(), tickStart, timeout)) {
					status = ResultStatus::timeout;
					break;
				}
			}

			if (status != ResultStatus::ok) {
				break;
			}

			LL_ADC_ClearFlag_EOCS(adcHandle);
			uint16 value = ReadConversionData();

			ByteConverter::Put<ByteOrder::little>(buffer, 0, value, bytes);
			buffer += bytes;
		}

		DisarmExternalRegularTrigger();
		state = ResultStatus::ready;
		return status;
	}





	// With VHAL_STM32_F4_DMA defined and a DMA set, the DMA reads the regular data register into the buffer, and the conversion ends
	// with its last request.
	// The DMA is checked before the ADC is enabled or any register is written, so a refusal starts nothing.
	virtual ResultStatus ReadByteArrayAsync(uint8 *buffer, uint16 size) override {
		// A size below one result would make dataNeed zero, and the first conversion would then write past the buffer.
		if (size / GetResolutionByte() == 0) {
			return ResultStatus::invalidParameter;
		}

		if (state != ResultStatus::ready) {
			return ResultStatus::busy;
		}

#if defined(VHAL_STM32_F4_DMA)
		if (dma != nullptr) {
			ResultStatus dmaStatus = CheckDma();
			if (dmaStatus != ResultStatus::ok) {
				return dmaStatus;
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

		state = ResultStatus::busy;
		dataNeed = size / GetResolutionByte();
		dataCounter = 0;
		dataPointer = buffer;
		dataPointerOriginal = buffer;


		LL_ADC_ClearFlag_EOCS(adcHandle);
		LL_ADC_ClearFlag_OVR(adcHandle);

#if defined(VHAL_STM32_F4_DMA)
		if (dma != nullptr) {
			// The count is in bytes. The stream divides it by its item width, which CheckDma() matched to the resolution, so a 6 or
			// 8-bit result fills one byte.
			uint32 adcDataAddr = LL_ADC_DMA_GetRegAddr(adcHandle, LL_ADC_DMA_REG_REGULAR_DATA);
			uint32 dmaBytes = static_cast<uint32>(dataNeed) * GetResolutionByte();
			ResultStatus dmaStatus = dma->Start(reinterpret_cast<const uint8*>(static_cast<std::uintptr_t>(adcDataAddr)), buffer, dmaBytes);
			if (dmaStatus != ResultStatus::ok) {
				state = ResultStatus::ready;
				return dmaStatus;
			}

			// DDS follows the DMA's circular mode (RM0090 13.13.3, RM0383 11.12.3). The DMA bit is written 0 and then 1 at each
			// start: with DDS cleared the hardware leaves it set after the last transfer, so a new transfer needs the write (RM0090
			// 13.8.1, RM0383 11.8.1).
			if (dma->GetParameters().circularMode) {
				adcHandle->CR2 |= ADC_CR2_DDS;
			} else {
				adcHandle->CR2 &= ~ADC_CR2_DDS;
			}
			adcHandle->CR2 &= ~ADC_CR2_DMA;
			adcHandle->CR2 |= ADC_CR2_DMA;

			// The end-of-conversion interrupt stays off: the DMA takes the results. An overrun is reported in DMA mode too.
			LL_ADC_DisableIT_EOCS(adcHandle);
			LL_ADC_EnableIT_OVR(adcHandle);

			if (IsRegularSoftwareTrigger()) {
				LL_ADC_REG_StartConversionSWStart(adcHandle);
			}
			ArmExternalRegularTrigger();

			return ResultStatus::ok;
		}
#endif

		LL_ADC_EnableIT_EOCS(adcHandle);
		LL_ADC_EnableIT_OVR(adcHandle);


		if (IsRegularSoftwareTrigger()) {
			LL_ADC_REG_StartConversionSWStart(adcHandle);
		}
		ArmExternalRegularTrigger();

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

		return Ok<uint32>(outSamplingTimeNs);
	}



private:
	// Clears the watchdog enable and its interrupt, then the flag.
	void DisableWatchdogUnit() {
		adcHandle->CR1 &= ~ADC_CR1_AWDEN;
		LL_ADC_DisableIT_AWD1(adcHandle);
		LL_ADC_ClearFlag_AWD1(adcHandle);
	}



	// The regular group runs on software when the configured source is the software code. EXTEN cannot tell the two apart: EXTEN 00
	// is software and also a disabled external trigger (RM0090 13.6, Table 67; the header's LL_ADC_REG_IsTriggerSourceSWStart at
	// stm32f4xx_ll_adc.h line 2222 reads EXTEN alone), so the source the port wrote decides.
	bool IsRegularSoftwareTrigger() {
		return regularParameters.triggerSource.Get() == LL_ADC_REG_TRIG_SOFTWARE;
	}


	// Arms the external regular trigger for a read: EXTEN takes the rising edge, the only edge the adapter has (RM0383 11.6, Table 41).
	// The software source is started by SWSTART, so nothing is armed for it.
	void ArmExternalRegularTrigger() {
		if (!IsRegularSoftwareTrigger()) {
			adcHandle->CR2 = (adcHandle->CR2 & ~ADC_CR2_EXTEN) | LL_ADC_REG_TRIG_EXT_RISING;
		}
	}


	// Disarms the external regular trigger when a read ends: EXTEN is 00, the trigger detection disabled (RM0383 11.6). A software read
	// is left as it is.
	void DisarmExternalRegularTrigger() {
		if (!IsRegularSoftwareTrigger()) {
			adcHandle->CR2 &= ~ADC_CR2_EXTEN;
		}
	}


	// Starts the group and clears its end flag. The software start uses JSWSTART; an external trigger has its edge set, which arms it.
	ResultStatus ArmInjected() {
		if (!LL_ADC_IsEnabled(adcHandle)) {
			LL_ADC_Enable(adcHandle);
			System::DelayUs(stabilizationTime);
		}

		if (!LL_ADC_IsEnabled(adcHandle)) {
			return ResultStatus::notAvailable;
		}

		LL_ADC_ClearFlag_JEOS(adcHandle);

		if (injectedParameters.triggerSource.Get() == LL_ADC_INJ_TRIG_SOFTWARE) {
			LL_ADC_INJ_StartConversionSWStart(adcHandle);
		} else {
			LL_ADC_INJ_StartConversionExtTrig(adcHandle, LL_ADC_INJ_TRIG_EXT_RISING);
		}

		return ResultStatus::ok;
	}



#if defined(VHAL_STM32_F4_DMA)
	// The request of this instance and the two DMA2 streams that carry it (RM0090 Table 44): ADC1 on channel 0 of streams 0 and 4,
	// ADC2 on channel 1 of streams 2 and 3, ADC3 on channel 2 of streams 0 and 1. RM0383 Table 28 (F411) lists ADC1 alone, so the
	// instances the device header does not define have no route.
	bool DmaRouteOf(uint32 &request, uint32 &firstStream, uint32 &secondStream) const {
		if (adcHandle == ADC1) {
			request = ADMA::Peripheral::Channel0.Get();
			firstStream = 0;
			secondStream = 4;
			return true;
		}

	#if defined(ADC2)
		if (adcHandle == ADC2) {
			request = ADMA::Peripheral::Channel1.Get();
			firstStream = 2;
			secondStream = 3;
			return true;
		}
	#endif

	#if defined(ADC3)
		if (adcHandle == ADC3) {
			request = ADMA::Peripheral::Channel2.Get();
			firstStream = 0;
			secondStream = 1;
			return true;
		}
	#endif

		return false;
	}



	// The DMA must be one of the streams of this instance, on its request, from the peripheral to memory, with the peripheral
	// address fixed, and with one item per sample: a byte at 6 and 8 bits, a halfword at 10 and 12 bits. A byte read of the
	// left-aligned register takes the wrong bits, so 6 and 8 bits with left alignment are refused.
	ResultStatus CheckDma() {
		uint32 request = 0;
		uint32 firstStream = 0;
		uint32 secondStream = 0;
		if (!DmaRouteOf(request, firstStream, secondStream)) {
			return ResultStatus::invalidParameter;
		}

		if (!dma->IsStream(DMA2, firstStream) && !dma->IsStream(DMA2, secondStream)) {
			return ResultStatus::invalidParameter;
		}

		if (GetResolutionByte() == 1 && parameters.dataAlignment == DataAlignment::Left) {
			return ResultStatus::invalidParameter;
		}

		if (dma->GetParameters().addressMode != ADMA::AddressMode::FixedToIncrementing) {
			return ResultStatus::invalidParameter;
		}

		ADMA::DataWidth width = (GetResolutionByte() == 1) ? ADMA::DataWidth::B8 : ADMA::DataWidth::B16;
		return dma->CheckPeripheral(request, ADMA::Direction::PeripheralToMemory, width);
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



	constexpr uint32 CastSequencersScanMode() const {
		switch (parameters.scanMode) {
			case ScanMode::Enable: return LL_ADC_SEQ_SCAN_ENABLE;
			case ScanMode::Disable: return LL_ADC_SEQ_SCAN_DISABLE;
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
		LL_ADC_REG_SEQ_SCAN_ENABLE_8RANKS,  LL_ADC_REG_SEQ_SCAN_ENABLE_9RANKS,
		LL_ADC_REG_SEQ_SCAN_ENABLE_10RANKS, LL_ADC_REG_SEQ_SCAN_ENABLE_11RANKS,
		LL_ADC_REG_SEQ_SCAN_ENABLE_12RANKS, LL_ADC_REG_SEQ_SCAN_ENABLE_13RANKS,
		LL_ADC_REG_SEQ_SCAN_ENABLE_14RANKS, LL_ADC_REG_SEQ_SCAN_ENABLE_15RANKS,
		LL_ADC_REG_SEQ_SCAN_ENABLE_16RANKS,
	};

	constexpr uint32 CastSequencerLength(uint8 val) const {
		SystemAssert(val <= 16 && val >= 1);
		return sequencerLengthArray[val - 1];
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



	static constexpr uint32 rankArray[] = {
		LL_ADC_REG_RANK_1,  LL_ADC_REG_RANK_2,  LL_ADC_REG_RANK_3,  LL_ADC_REG_RANK_4,
		LL_ADC_REG_RANK_5,  LL_ADC_REG_RANK_6,  LL_ADC_REG_RANK_7,  LL_ADC_REG_RANK_8,
		LL_ADC_REG_RANK_9,  LL_ADC_REG_RANK_10, LL_ADC_REG_RANK_11, LL_ADC_REG_RANK_12,
		LL_ADC_REG_RANK_13, LL_ADC_REG_RANK_14, LL_ADC_REG_RANK_15, LL_ADC_REG_RANK_16
	};

	constexpr uint32 CastRank(uint8 val) const {
		SystemAssert(val <= 16 && val >= 1);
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
		static const uint8 arraySize = 8;
		struct SamplingElement { uint32 reg; uint32 val; };
		static const SamplingElement samplingArray[arraySize] = {
			{ LL_ADC_SAMPLINGTIME_3CYCLES, 		3000   },
			{ LL_ADC_SAMPLINGTIME_15CYCLES,		15000  },
			{ LL_ADC_SAMPLINGTIME_28CYCLES, 	28000  },
			{ LL_ADC_SAMPLINGTIME_56CYCLES, 	56000  },
			{ LL_ADC_SAMPLINGTIME_84CYCLES, 	84000  },
			{ LL_ADC_SAMPLINGTIME_112CYCLES,	112000 },
			{ LL_ADC_SAMPLINGTIME_144CYCLES, 	144000 },
			{ LL_ADC_SAMPLINGTIME_480CYCLES,	480000 }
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
