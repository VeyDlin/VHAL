#pragma once
#include <Adapter/ADCAdapter.h>
#include <Utilities/Data/ByteConverter.h>
#include <Utilities/Time/Ticks.h>
#include <span>


// The F1 ADC (RM0008 section 11). The F1 has 12-bit conversions only, channels 0 to 17, one analog watchdog, no overrun
// flag, and no end-of-sampling flag. Its LL library has no init function, no reset-calibration function and no overrun flag,
// so the adapter writes those registers itself where the F4 adapter calls LL.
using AADC = class ADCAdapterF1;


class ADCAdapterF1: public ADCAdapter<ADC_TypeDef> {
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
	ADCAdapterF1() = default;
	ADCAdapterF1(ADC_TypeDef *adc):ADCAdapter(adc) { }
	virtual ~ADCAdapterF1() = default;


	virtual inline void IrqHandler() override {
		ConversionInterrupt();
		InjectedInterrupt();
		WatchDogInterrupt();
	}


	virtual void AbortRegular() override {
		LL_ADC_DisableIT_EOS(adcHandle);
		state = ResultStatus::ready;
	}


	virtual void AbortInjected() override {
		LL_ADC_DisableIT_JEOS(adcHandle);
		LL_ADC_ClearFlag_JEOS(adcHandle);
		state = ResultStatus::ready;
	}


	virtual void AbortWatchDog() override {
		DisableWatchdogUnit();
		state = ResultStatus::ready;
	}


	virtual void AbortSampling() override { }

	virtual void AbortConfigurationReady() override { }


	// The F1 has no end-of-sampling flag or interrupt (RM0008 11.11 and 11.12.1), so the event is refused.
	virtual ResultStatus SetSamplingEvent(bool) override {
		return ResultStatus::notSupported;
	}


	// Resets the calibration registers, then calibrates. Each step waits until the part clears its bit (RM0008 11.4). The ADC
	// must be on for two ADC clock cycles before the calibration starts, so ADON is set first, with the power-up wait.
	virtual ResultStatus Calibration() override {
		if (!LL_ADC_IsEnabled(adcHandle)) {
			LL_ADC_Enable(adcHandle);
			System::DelayUs(stabilizationTime);
		}

		if (!LL_ADC_IsEnabled(adcHandle)) {
			return ResultStatus::notAvailable;
		}

		adcHandle->CR2 |= ADC_CR2_RSTCAL;
		uint32 tickStart = System::GetTick32();
		while ((adcHandle->CR2 & ADC_CR2_RSTCAL) != 0U) {
			if (Ticks::Exceeded(System::GetTick32(), tickStart, timeout)) {
				return ResultStatus::timeout;
			}
		}

		LL_ADC_StartCalibration(adcHandle);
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
		if (number != 1) {
			return ResultStatus::invalidParameter;
		}

		DisableWatchdogUnit();
		return ResultStatus::ok;
	}


	// The software trigger starts the group now. An external trigger is armed: its edge is set and the event starts the group.
	// The end-of-sequence interrupt is enabled, so the group calls onInterrupt(Irq::Injected, 0) when it ends.
	virtual ResultStatus StartInjected() override {
		if (injectedLength == 0) {
			return ResultStatus::noInit;
		}

		LL_ADC_EnableIT_JEOS(adcHandle);
		return ArmInjected();
	}


	// The injected results are JDR1 to JDR4, read by rank (RM0008 11.12.13).
	virtual Result<uint16> ReadInjected(uint8 rank) override {
		if (rank < 1 || rank > 4) {
			return { ResultStatus::invalidParameter };
		}

		return Ok<uint16>(LL_ADC_INJ_ReadConversionData12(adcHandle, injectedRankArray[rank - 1]));
	}


	// Blocking read of the whole injected group. The end-of-sequence interrupt stays off, so the handler does not clear the flag
	// this read waits for.
	virtual ResultStatus ReadInjectedGroup(std::span<uint16> out) override {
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
		LL_ADC_SetDataAlignment(adcHandle, CastDataAlignment());

		return AfterInitialization();
	}


	// The regular sequence length is the number of ranks minus one (RM0008 11.12.9). The conversion is single or continuous, and
	// the DMA request is off: the adapter reads the data register itself.
	virtual ResultStatus RegularInitialization(uint8 rankLength) override {
		if (rankLength < 1 || rankLength > 16) {
			return ResultStatus::invalidParameter;
		}

		LL_ADC_REG_SetTriggerSource(adcHandle, regularParameters.triggerSource.Get());
		LL_ADC_REG_SetSequencerLength(adcHandle, sequencerLengthArray[rankLength - 1]);
		LL_ADC_REG_SetContinuousMode(adcHandle, CastContinuousMode(regularParameters.continuousMode));
		LL_ADC_REG_SetDMATransfer(adcHandle, LL_ADC_REG_DMA_TRANSFER_NONE);

		return ResultStatus::ok;
	}


	// Writes the injected sequence. JL holds the length minus one, and the channels fill the last slots of JSQ (RM0008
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

		state = ResultStatus::ready;
		return status;
	}


	// The end-of-conversion interrupt takes the results into the buffer. A size below one result is refused before the first
	// conversion could write past the buffer.
	virtual ResultStatus ReadByteArrayAsync(uint8 *buffer, uint16 size) override {
		if (size / GetResolutionByte() == 0) {
			return ResultStatus::invalidParameter;
		}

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

		state = ResultStatus::busy;
		dataNeed = size / GetResolutionByte();
		dataCounter = 0;
		dataPointer = buffer;
		dataPointerOriginal = buffer;

		LL_ADC_ClearFlag_EOS(adcHandle);
		LL_ADC_EnableIT_EOS(adcHandle);

		if (LL_ADC_REG_IsTriggerSourceSWStart(adcHandle)) {
			LL_ADC_REG_StartConversionSWStart(adcHandle);
		}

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
