#pragma once
#include <Adapter/AdcAdapter.h>
#include <Utilities/Data/ByteConverter.h>
#include <Utilities/Time/Ticks.h>
#if defined(VHAL_STM32_F1_DMA)
	#include "DmaAdapterF1.h"
#endif
#include <cstdint>
#include <span>


// The F1 ADC (RM0008 section 11). The F1 has 12-bit conversions only, channels 0 to 17, one analog watchdog, no overrun
// flag, and no end-of-sampling flag. Its LL library has no init function, no reset-calibration function and no overrun flag,
// so the adapter writes those registers itself where the F4 adapter calls LL.
using AAdc = class AdcAdapterF1;


#if defined(VHAL_STM32_F1_DMA)
class AdcAdapterF1: public AdcAdapter<ADC_TypeDef, ADma> {
#else
class AdcAdapterF1: public AdcAdapter<ADC_TypeDef> {
#endif
public:
	struct TriggerSource {
		static inline constexpr TriggerSourceOption Software         { LL_ADC_REG_TRIG_SOFTWARE };
		static inline constexpr TriggerSourceOption Timer1Channel1   { LL_ADC_REG_TRIG_EXT_TIM1_CH1 };
		static inline constexpr TriggerSourceOption Timer1Channel2   { LL_ADC_REG_TRIG_EXT_TIM1_CH2 };
		static inline constexpr TriggerSourceOption Timer1Channel3   { LL_ADC_REG_TRIG_EXT_TIM1_CH3 };
		static inline constexpr TriggerSourceOption Timer2Channel2   { LL_ADC_REG_TRIG_EXT_TIM2_CH2 };
		static inline constexpr TriggerSourceOption Timer3Trigger    { LL_ADC_REG_TRIG_EXT_TIM3_TRGO };
		static inline constexpr TriggerSourceOption Timer4Channel4   { LL_ADC_REG_TRIG_EXT_TIM4_CH4 };
		static inline constexpr TriggerSourceOption InterruptLine11  { LL_ADC_REG_TRIG_EXT_EXTI_LINE11 };
	};


	// The regular sources are the ADC1 and ADC2 ones of RM0008 Table 67. The ADC3 sources (TIM2_CH3, TIM3_CH1, TIM5, TIM8) are not
	// in the adapter: ADC3 is not supported.


	// The injected group has its own trigger field (JEXTSEL in CR2, RM0008 11.12.3, Table 68), so its sources are not the regular ones.
	struct InjectedTriggerSource {
		static inline constexpr TriggerSourceOption Software         { LL_ADC_INJ_TRIG_SOFTWARE };
		static inline constexpr TriggerSourceOption Timer1Trigger    { LL_ADC_INJ_TRIG_EXT_TIM1_TRGO };
		static inline constexpr TriggerSourceOption Timer1Channel4   { LL_ADC_INJ_TRIG_EXT_TIM1_CH4 };
		static inline constexpr TriggerSourceOption Timer2Trigger    { LL_ADC_INJ_TRIG_EXT_TIM2_TRGO };
		static inline constexpr TriggerSourceOption Timer2Channel1   { LL_ADC_INJ_TRIG_EXT_TIM2_CH1 };
		static inline constexpr TriggerSourceOption Timer3Channel4   { LL_ADC_INJ_TRIG_EXT_TIM3_CH4 };
		static inline constexpr TriggerSourceOption Timer4Trigger    { LL_ADC_INJ_TRIG_EXT_TIM4_TRGO };
		static inline constexpr TriggerSourceOption InterruptLine15  { LL_ADC_INJ_TRIG_EXT_EXTI_LINE15 };
	};


protected:
	// tSTAB, the power-up time, is at most 1 us (DS5319 Table 47), so the wait after ADON is one microsecond.
	constexpr static uint32 stabilizationTime = 1;

	// The analog watchdog compares the 12-bit converted value before the alignment (RM0008 11.3.7), so its thresholds are 12 bits.
	constexpr static uint8 watchdogCompareBits = 12;

	// The F1 has channels 0 to 17. Channel 18 is the F4 only.
	constexpr static uint8 lastChannel = 17;

	uint8 injectedChannels[4] = { 0, 0, 0, 0 };
	uint8 injectedLength = 0;


public:
	AdcAdapterF1() = default;
	AdcAdapterF1(ADC_TypeDef *adc):AdcAdapter(adc) { }
	~AdcAdapterF1() {
		if(peripheryState == PeripheryState::initialized) {
			Deinitialization();
		}
	}


	// Turns the ADC instance off and resets its registers, in the order of LL_ADC_DeInit (stm32f1xx_ll_adc.c). The conversions end
	// first, and the instance is disabled with both triggers set to software, so no external event starts a conversion while it
	// stops. LL_ADC_DeInit is not called: on the F1 it also clears DUALMOD (the dual mode of the ADC1 and ADC2 pair) and TSVREFE
	// (the temperature sensor and VREFINT enable), which both ADCs share. This port writes the instance's own registers as the
	// function does, and keeps those two bits. The cached state is reset to that of a fresh adapter.
	virtual ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if(status != ResultStatus::ok) {
			return status;
		}

		AbortAll();

		if(LL_ADC_IsEnabled(adcHandle)) {
			ModifyControlRegisterTwo(ADC_CR2_EXTSEL, LL_ADC_REG_TRIG_SOFTWARE);
			ModifyControlRegisterTwo(ADC_CR2_JEXTSEL, LL_ADC_INJ_TRIG_SOFTWARE);
			ModifyControlRegisterTwo(ADC_CR2_ADON, 0U);
		}

		adcHandle->SR &= ~(ADC_SR_STRT | ADC_SR_JSTRT | ADC_SR_EOS | ADC_SR_JEOS | ADC_SR_AWD);

		// DUALMOD is not in this mask: it belongs to the pair.
		adcHandle->CR1 &= ~(ADC_CR1_AWDEN | ADC_CR1_JAWDEN | ADC_CR1_DISCNUM | ADC_CR1_JDISCEN | ADC_CR1_DISCEN | ADC_CR1_JAUTO
			| ADC_CR1_AWDSGL | ADC_CR1_SCAN | ADC_CR1_JEOSIE | ADC_CR1_AWDIE | ADC_CR1_EOSIE | ADC_CR1_AWDCH);

		// TSVREFE is not in this mask: it is shared with the temperature sensor and VREFINT.
		ModifyControlRegisterTwo(ADC_CR2_SWSTART | ADC_CR2_EXTTRIG | ADC_CR2_EXTSEL | ADC_CR2_JSWSTART | ADC_CR2_JEXTTRIG | ADC_CR2_JEXTSEL
			| ADC_CR2_ALIGN | ADC_CR2_DMA | ADC_CR2_RSTCAL | ADC_CR2_CAL | ADC_CR2_CONT | ADC_CR2_ADON, 0U);

		adcHandle->SMPR1 &= ~(ADC_SMPR1_SMP17 | ADC_SMPR1_SMP16 | ADC_SMPR1_SMP15 | ADC_SMPR1_SMP14 | ADC_SMPR1_SMP13
			| ADC_SMPR1_SMP12 | ADC_SMPR1_SMP11 | ADC_SMPR1_SMP10);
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
		for(uint8 index = 0; index < 4; index++) {
			injectedChannels[index] = 0;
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


	virtual inline void IrqHandler() override {
		ConversionInterrupt();
		InjectedInterrupt();
		WatchDogInterrupt();
	}


#if defined(VHAL_STM32_F1_DMA)
	// Hooks the DMA's transfer complete and error to this group, as AdcAdapterG4 does. The F1 has no DDS bit and no overrun flag
	// (RM0008 11.12.1 and 11.12.3), so the ADC's DMA request (CR2.DMA) is not ended by the part. A normal DMA that completes clears
	// it here, so the next start begins clean. A circular DMA never completes, so it keeps the request. A DMA error ends the run,
	// so the request is cleared as well, and it is reported as an overrun, because the data did not reach memory.
	virtual void SetDma(ADma *dmaAdapter) override {
		dma = dmaAdapter;
		if (dma != nullptr) {
			ADma *source = dma;
			dma->SetOnTransferComplete([this, source]() {
				if (!source->GetParameters().circularMode) {
					ConfigureDmaRequest(false);
					DisarmExternalRegularTrigger();
				}
				state = ResultStatus::ready;
				CallInterrupt(Irq::Conversion);
			});
			dma->SetOnError([this]() {
				ConfigureDmaRequest(false);
				DisarmExternalRegularTrigger();
				state = ResultStatus::ready;
				CallError(Error::Overrun);
			});
		}
	}
#endif


	virtual void AbortRegular() override {
#if defined(VHAL_STM32_F1_DMA)
		// Stops the DMA and clears the ADC's request, as AdcAdapterG4 does.
		if (dma != nullptr) {
			dma->Stop();
			ConfigureDmaRequest(false);
		}
#endif
		ModifyControlRegisterTwo(ADC_CR2_EXTTRIG, 0U);
		LL_ADC_DisableIT_EOS(adcHandle);
		state = ResultStatus::ready;
	}


	virtual void AbortInjected() override {
		LL_ADC_DisableIT_JEOS(adcHandle);
		LL_ADC_ClearFlag_JEOS(adcHandle);
		state = ResultStatus::ready;
	}


	// The state belongs to the regular read, so a watchdog abort leaves it alone (AbortAll ends the read through AbortRegular).
	virtual void AbortWatchDog() override {
		DisableWatchdogUnit();
	}


	virtual void AbortSampling() override { }

	virtual void AbortConfigurationReady() override { }


	// The F1 has no end-of-sampling flag or interrupt (RM0008 11.11 and 11.12.1), so the event is refused.
	virtual ResultStatus SetSamplingEvent(bool) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return ResultStatus::notSupported;
	}


	// Resets the calibration registers, then calibrates. Each step waits until the part clears its bit (RM0008 11.4). The ADC
	// must be on for two ADC clock cycles before the calibration starts, so ADON is set first, with the power-up wait.
	virtual ResultStatus Calibration() override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (!LL_ADC_IsEnabled(adcHandle)) {
			LL_ADC_Enable(adcHandle);
			System::DelayUs(stabilizationTime);
		}

		if (!LL_ADC_IsEnabled(adcHandle)) {
			return ResultStatus::notAvailable;
		}

		ModifyControlRegisterTwo(0U, ADC_CR2_RSTCAL);
		uint32 tickStart = System::GetTick32();
		while ((adcHandle->CR2 & ADC_CR2_RSTCAL) != 0U) {
			if (Ticks::Exceeded(System::GetTick32(), tickStart, timeout)) {
				return ResultStatus::timeout;
			}
		}

		ModifyControlRegisterTwo(0U, ADC_CR2_CAL);
		tickStart = System::GetTick32();
		while (LL_ADC_IsCalibrationOnGoing(adcHandle) != 0U) {
			if (Ticks::Exceeded(System::GetTick32(), tickStart, timeout)) {
				return ResultStatus::timeout;
			}
		}

		return ResultStatus::ok;
	}


	// The analog watchdog (RM0008 11.3.7; CR1 bits of 11.12.2; thresholds of 11.12.7 and 11.12.8). CR1 AWDEN enables it, AWDSGL selects one channel (AWDCH) or
	// all regular channels, and AWDIE enables its interrupt. The thresholds are 12 bits, compared before the alignment. The F1
	// has one watchdog, so number 2 and 3 are refused, and channels 18 and above do not exist.
	virtual ResultStatus SetWatchdog(const WatchdogParameters &val) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (val.number != 1) {
			return ResultStatus::invalidParameter;
		}

		if (!val.allChannels && val.channel > lastChannel) {
			return ResultStatus::invalidParameter;
		}

		uint16 low = 0;
		uint16 high = 0;
		if (ConvertWatchdogThresholds(val, watchdogCompareBits, low, high) != ResultStatus::ok) {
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


	// The injected results are JDR1 to JDR4, read by rank (RM0008 11.12.13).
	virtual Result<uint16> ReadInjected(uint8 rank) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (rank < 1 || rank > 4) {
			return { ResultStatus::invalidParameter };
		}

		return Ok<uint16>(LL_ADC_INJ_ReadConversionData12(adcHandle, injectedRankArray[rank - 1]));
	}


	// Blocking read of the whole injected group. The end-of-sequence interrupt stays off, so the handler does not clear the flag
	// this read waits for.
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
			out[i] = LL_ADC_INJ_ReadConversionData12(adcHandle, injectedRankArray[i]);
		}

		return ResultStatus::ok;
	}


protected:
	inline void ConversionInterrupt() {
		if (!LL_ADC_IsActiveFlag_EOS(adcHandle) || !LL_ADC_IsEnabledIT_EOS(adcHandle)) {
			return;
		}
		LL_ADC_ClearFlag_EOS(adcHandle);

		uint16 value = ReadConversionData();

		uint8 bytes = GetResolutionByte();
		ByteConverter::Put<ByteOrder::little>(dataPointer, 0, value, bytes);
		dataPointer += bytes;

		if (++dataCounter < dataNeed) {
			return;
		}

		if (regularParameters.continuousMode == ContinuousMode::Single) {
			LL_ADC_DisableIT_EOS(adcHandle);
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


	inline uint16 ReadConversionData() {
		return LL_ADC_REG_ReadConversionData12(adcHandle);
	}


	// The F1 has no LL_ADC_Init: the resolution is always 12 bits, so the other resolutions are refused here. The scan mode is
	// CR1.SCAN and the alignment is CR2.ALIGN.
	virtual ResultStatus Initialization() override {
		auto status = BeforeInitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		if (parameters.resolution != Resolution::B12) {
			return ResultStatus::invalidParameter;
		}

		LL_ADC_SetSequencersScanMode(adcHandle, CastSequencersScanMode());
		ModifyControlRegisterTwo(ADC_CR2_ALIGN, CastDataAlignment());

		return AfterInitialization();
	}


	// The regular sequence length is the number of ranks minus one (RM0008 11.12.9). The conversion is single or continuous, and
	// the DMA request is off: the adapter reads the data register itself.
	virtual ResultStatus RegularInitialization(uint8 rankLength) override {
		if (rankLength < 1 || rankLength > 16) {
			return ResultStatus::invalidParameter;
		}

		ModifyControlRegisterTwo(ADC_CR2_EXTSEL, regularParameters.triggerSource.Get());
		// The new source is in EXTSEL now, so the helper sees it. A leftover EXTTRIG from an earlier read goes, and a read arms it again.
		DisarmExternalRegularTrigger();
		LL_ADC_REG_SetSequencerLength(adcHandle, sequencerLengthArray[rankLength - 1]);
		ModifyControlRegisterTwo(ADC_CR2_CONT, CastContinuousMode(regularParameters.continuousMode));
		ModifyControlRegisterTwo(ADC_CR2_DMA, LL_ADC_REG_DMA_TRANSFER_NONE);

		return ResultStatus::ok;
	}


	// Writes the injected sequence. JL holds the length minus one, and the channels fill the last slots of JSQ (RM0008
	// section 11.12.12): a group of n channels takes the slots 4 - n + 1 to 4.
	virtual ResultStatus InjectedInitialization(uint8 rankLength) override {
		if (rankLength < 1 || rankLength > 4) {
			return ResultStatus::invalidParameter;
		}

		ModifyControlRegisterTwo(ADC_CR2_JEXTSEL, injectedParameters.triggerSource.Get());
		LL_ADC_INJ_SetSequencerLength(adcHandle, injectedLengthArray[rankLength - 1]);

		for (uint8 i = 0; i < rankLength; i++) {
			LL_ADC_INJ_SetSequencerRanks(adcHandle, injectedRankArray[4 - rankLength + i], CastChannel(injectedChannels[i]));
		}

		injectedLength = rankLength;
		return ResultStatus::ok;
	}


	// Blocking single read. With a software trigger it starts one conversion, and with an external trigger it waits for the
	// trigger. Each end of conversion is waited for with the adapter timeout. Each result is 12 bits in two bytes, low byte
	// first, so a read of size bytes gets size / 2 results. Results past the length of the regular sequence never come, and the
	// read then ends with timeout.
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
		LL_ADC_DisableIT_EOS(adcHandle);
		LL_ADC_ClearFlag_EOS(adcHandle);

		if (LL_ADC_REG_IsTriggerSourceSWStart(adcHandle)) {
			LL_ADC_REG_StartConversionSWStart(adcHandle);
		}
		ArmExternalRegularTrigger();

		ResultStatus status = ResultStatus::ok;

		for (uint16 i = 0; i < count && status == ResultStatus::ok; i++) {
			uint32 tickStart = System::GetTick32();

			while (!LL_ADC_IsActiveFlag_EOS(adcHandle)) {
				if (Ticks::Exceeded(System::GetTick32(), tickStart, timeout)) {
					status = ResultStatus::timeout;
					break;
				}
			}

			if (status != ResultStatus::ok) {
				break;
			}

			LL_ADC_ClearFlag_EOS(adcHandle);
			uint16 value = ReadConversionData();

			ByteConverter::Put<ByteOrder::little>(buffer, 0, value, bytes);
			buffer += bytes;
		}

		DisarmExternalRegularTrigger();
		state = ResultStatus::ready;
		return status;
	}


	// The end-of-conversion interrupt takes the results into the buffer. A size below one result is refused before the first
	// conversion could write past the buffer.
	// With VHAL_STM32_F1_DMA defined and a DMA set, the group is read by the DMA (RM0008 11.8): the DMA moves ADC_DR into the
	// buffer, and the end-of-conversion interrupt stays off. The DMA is checked first, so a refused start touches nothing.
	virtual ResultStatus ReadByteArrayAsync(uint8 *buffer, uint16 size) override {
		if (size / GetResolutionByte() == 0) {
			return ResultStatus::invalidParameter;
		}

		if (state != ResultStatus::ready) {
			return ResultStatus::busy;
		}

#if defined(VHAL_STM32_F1_DMA)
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

		state = ResultStatus::busy;
		dataNeed = size / GetResolutionByte();
		dataCounter = 0;
		dataPointer = buffer;
		dataPointerOriginal = buffer;

		LL_ADC_ClearFlag_EOS(adcHandle);

#if defined(VHAL_STM32_F1_DMA)
		if (dma != nullptr) {
			// A continuous interrupt read leaves its end-of-conversion interrupt on, so it is turned off here: the DMA takes the data.
			LL_ADC_DisableIT_EOS(adcHandle);

			// The DMA reads ADC_DR into the buffer. Its count is in bytes, and CheckDma() has matched its item to the 12-bit halfword.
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

			// The F1 has one request bit, CR2.DMA, and no DDS bit (RM0008 11.12.3), so the request is set for a normal and a circular DMA
			// alike. The request is set after the DMA channel is enabled, and the conversion starts as the interrupt path does.
			ConfigureDmaRequest(true);
			if (LL_ADC_REG_IsTriggerSourceSWStart(adcHandle)) {
				LL_ADC_REG_StartConversionSWStart(adcHandle);
			}
			ArmExternalRegularTrigger();

			return ResultStatus::ok;
		}
#endif

		LL_ADC_EnableIT_EOS(adcHandle);

		if (LL_ADC_REG_IsTriggerSourceSWStart(adcHandle)) {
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

		if (channel.channel > lastChannel) {
			return { ResultStatus::invalidParameter };
		}

		uint32 outSamplingTimeNs = 0;
		uint32 samplingTime = CastSamplingTime(channel.maxSamplingTimeNs, outSamplingTimeNs);

		injectedChannels[rank - 1] = channel.channel;
		LL_ADC_SetChannelSamplingTime(adcHandle, CastChannel(channel.channel), samplingTime);

		return Ok<uint32>(outSamplingTimeNs);
	}


	virtual Result<uint32> SetRegularChannel(const RegularChannel &channel, uint8 rank) override {
		if (channel.channel > lastChannel) {
			return { ResultStatus::invalidParameter };
		}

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


	// Every CR2 change goes through here, except the ADC enable (LL_ADC_Enable, ADON from 0 to 1, which only powers the ADC up, RM0008
	// 11.3.1) and the software starts. The bits of clearMask are cleared, those of setMask are set, and CR2 is written only when the
	// value changes. RM0008 11.12.3, ADON: "Conversion starts when this bit holds a value of 1 and a 1 is written to it", and a change
	// of any other bit in the same write does not trigger it. So a write that keeps ADON at 1 and changes no other bit starts a
	// regular conversion on a running ADC, and it is skipped here.
	void ModifyControlRegisterTwo(uint32 clearMask, uint32 setMask) {
		uint32 current = adcHandle->CR2;
		uint32 value = (current & ~clearMask) | setMask;
		if (value == current) {
			return;
		}

		adcHandle->CR2 = value;
	}


	// Arms an external regular trigger for a read (RM0008 11.12.3, EXTTRIG). The part converts on the rising edge of the event
	// (RM0008 11.7), the only edge the regular group has, so nothing selects it. The software source is started by SWSTART, so
	// nothing is armed for it.
	void ArmExternalRegularTrigger() {
		if (!LL_ADC_REG_IsTriggerSourceSWStart(adcHandle)) {
			ModifyControlRegisterTwo(0U, LL_ADC_REG_TRIG_EXT_RISING);
		}
	}


	// Disarms the external regular trigger when a read ends (RM0008 11.12.3, EXTTRIG). A software read is left as it is.
	void DisarmExternalRegularTrigger() {
		if (!LL_ADC_REG_IsTriggerSourceSWStart(adcHandle)) {
			ModifyControlRegisterTwo(ADC_CR2_EXTTRIG, 0U);
		}
	}


#if defined(VHAL_STM32_F1_DMA)
	// The DMA must serve this instance and move the regular data the way the ADC writes it: ADC1 takes the request of DMA1 channel 1,
	// and ADC3 the request of DMA2 channel 5 (RM0008 13.3.7, Tables 78 and 79). ADC2 has no DMA request (RM0008 11.8), so a DMA on
	// it is notSupported. The DMA moves peripheral to memory, with a fixed peripheral address, and its item is one 12-bit sample in
	// a halfword (RM0008 11.12.14). Every other refusal is invalidParameter.
	ResultStatus CheckDma() {
#if defined(ADC2)
		if (adcHandle == ADC2) {
			return ResultStatus::notSupported;
		}
#endif

		uint32 request = 0;
		if (InstanceDmaRequest(request) != ResultStatus::ok) {
			return ResultStatus::invalidParameter;
		}

		if (dma->GetParameters().addressMode != ADma::AddressMode::FixedToIncrementing) {
			return ResultStatus::invalidParameter;
		}

		return dma->CheckPeripheral(request, ADma::Direction::PeripheralToMemory, ADma::DataWidth::B16);
	}


	// Sets or clears CR2.DMA through ModifyControlRegisterTwo, so CR2 is not written when the bit does not change (RM0008 11.12.3).
	void ConfigureDmaRequest(bool enable) {
		if (enable) {
			ModifyControlRegisterTwo(0U, ADC_CR2_DMA);
		} else {
			ModifyControlRegisterTwo(ADC_CR2_DMA, 0U);
		}
	}


	// The DMA request of this instance: the request codes of DMA1 channel 1 for ADC1 and of DMA2 channel 5 for ADC3 (RM0008
	// Tables 78 and 79). ADC3 exists on the high-density and XL-density parts only, so its branch is compiled where it is defined.
	ResultStatus InstanceDmaRequest(uint32 &request) const {
		if (adcHandle == ADC1) {
			request = ADma::Peripheral::Adc1.Get();
			return ResultStatus::ok;
		}
#if defined(ADC3)
		if (adcHandle == ADC3) {
			request = ADma::Peripheral::Adc3.Get();
			return ResultStatus::ok;
		}
#endif
		return ResultStatus::invalidParameter;
	}
#endif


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
			ModifyControlRegisterTwo(0U, LL_ADC_INJ_TRIG_EXT_RISING);
		}

		return ResultStatus::ok;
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


	// The length field of SQR1 holds the number of ranks minus one, so index n - 1 gives the field for n ranks.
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
		LL_ADC_CHANNEL_0,  LL_ADC_CHANNEL_1,  LL_ADC_CHANNEL_2,  LL_ADC_CHANNEL_3,
		LL_ADC_CHANNEL_4,  LL_ADC_CHANNEL_5,  LL_ADC_CHANNEL_6,  LL_ADC_CHANNEL_7,
		LL_ADC_CHANNEL_8,  LL_ADC_CHANNEL_9,  LL_ADC_CHANNEL_10, LL_ADC_CHANNEL_11,
		LL_ADC_CHANNEL_12, LL_ADC_CHANNEL_13, LL_ADC_CHANNEL_14, LL_ADC_CHANNEL_15,
		LL_ADC_CHANNEL_16, LL_ADC_CHANNEL_17
	};

	constexpr uint32 CastChannel(uint8 val) const {
		SystemAssert(val <= lastChannel);
		return channelArray[val];
	}


	// The sampling times of the F1 at the 14 MHz ADC clock, the most the part allows (DS5319 Table 47): each entry is its
	// cycles at 14 MHz, rounded up to the next nanosecond. A slower ADC clock lengthens each entry, so the figure is a minimum.
	uint32 CastSamplingTime(uint32 maxSamplingTimeNs, uint32 &outSamplingTimeNs) {
		static const uint8 arraySize = 8;
		struct SamplingElement { uint32 reg; uint32 val; };
		static const SamplingElement samplingArray[arraySize] = {
			{ LL_ADC_SAMPLINGTIME_1CYCLE_5,   108    },
			{ LL_ADC_SAMPLINGTIME_7CYCLES_5,  536    },
			{ LL_ADC_SAMPLINGTIME_13CYCLES_5, 965    },
			{ LL_ADC_SAMPLINGTIME_28CYCLES_5, 2036   },
			{ LL_ADC_SAMPLINGTIME_41CYCLES_5, 2965   },
			{ LL_ADC_SAMPLINGTIME_55CYCLES_5, 3965   },
			{ LL_ADC_SAMPLINGTIME_71CYCLES_5, 5108   },
			{ LL_ADC_SAMPLINGTIME_239CYCLES_5, 17108 }
		};

		if (maxSamplingTimeNs == 0) {
			outSamplingTimeNs = samplingArray[0].val;
			return samplingArray[0].reg;
		}

		for (uint8 i = 0; i < arraySize; i++) {
			if (maxSamplingTimeNs <= samplingArray[i].val) {
				outSamplingTimeNs = samplingArray[i].val;
				return samplingArray[i].reg;
			}
		}

		outSamplingTimeNs = samplingArray[arraySize - 1].val;
		return samplingArray[arraySize - 1].reg;
	}
};
