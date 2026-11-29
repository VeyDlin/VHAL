#pragma once
#include <Adapter/ADCAdapter.h>
#include <Utilities/Time/Ticks.h>


using AADC = class ADCAdapterF4;


class ADCAdapterF4: public ADCAdapter<ADC_TypeDef> {
protected:
	constexpr static uint32 stabilizationTime = 3;
	constexpr static uint32 tempSensorStabilizationTime = 3;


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
	virtual ~ADCAdapterF4() = default;


	virtual inline void IrqHandler() override {
		ConversionInterrupt();
		InjectedInterrupt();
		WatchDogInterrupt();
		ErrorInterrupt();
	}


	virtual void AbortRegular() override {
		LL_ADC_DisableIT_EOCS(adcHandle);
		LL_ADC_DisableIT_OVR(adcHandle);
		state = ResultStatus::ready;
	}


	virtual void AbortInjected() override {
		LL_ADC_ClearFlag_JEOS(adcHandle);
		LL_ADC_DisableIT_OVR(adcHandle);
		state = ResultStatus::ready;
	}


	virtual void AbortWatchDog() override {
		LL_ADC_ClearFlag_AWD1(adcHandle);
		LL_ADC_DisableIT_OVR(adcHandle);
		state = ResultStatus::ready;
	}


	virtual void AbortSampling() override { }

	virtual void AbortConfigurationReady() override { }


	virtual ResultStatus Calibration() override {
		return ResultStatus::notSupported;
	}



protected:
	inline void ConversionInterrupt() {
		if (!LL_ADC_IsActiveFlag_EOCS(adcHandle) || !LL_ADC_IsEnabledIT_EOCS(adcHandle)) {
			return;
		}
		LL_ADC_ClearFlag_EOCS(adcHandle);

		lastData = ReadConversionData();

		switch (GetResolutionByte()) {
			case 1: *(uint8 *)dataPointer = static_cast<uint8>(lastData);  break;
			case 2: *(uint16*)dataPointer = static_cast<uint16>(lastData); break;
			default: SystemAbort();
		}
		dataPointer += GetResolutionByte();

		if (++dataCounter < dataNeed) {
			return;
		}

		if (regularParameters.continuousMode == ContinuousMode::Single) {
			LL_ADC_DisableIT_EOCS(adcHandle);
			LL_ADC_DisableIT_OVR(adcHandle);
			dataNeed = 0;
		}

		dataCounter = 0;
		dataPointer = dataPointerOriginal;
		state = ResultStatus::ready;

		CallInterrupt(Irq::Conversion);
	}





	inline void InjectedInterrupt() {
		if (!LL_ADC_IsActiveFlag_JEOS(adcHandle) || !LL_ADC_IsEnabledIT_JEOS(adcHandle)) {
			return;
		}

		if (
			LL_ADC_INJ_IsTriggerSourceSWStart(adcHandle)
			&&
			(LL_ADC_INJ_GetSequencerLength(adcHandle) || LL_ADC_REG_GetFlagEndOfConversion(adcHandle))
			&&
			(
				LL_ADC_INJ_GetTrigAuto(adcHandle) == LL_ADC_INJ_TRIG_INDEPENDENT &&
				LL_ADC_REG_IsTriggerSourceSWStart(adcHandle) &&
				injectedParameters.continuousMode == ContinuousMode::Single
			)
		) {
			LL_ADC_DisableIT_JEOS(adcHandle);
		}

		LL_ADC_ClearFlag_JEOS(adcHandle);

		lastData = ReadConversionData();
		state = ResultStatus::ready;

		CallInterrupt(Irq::Injected);
	}





	inline void WatchDogInterrupt() {
		if (!LL_ADC_IsActiveFlag_AWD1(adcHandle) || !LL_ADC_IsEnabledIT_AWD1(adcHandle)) {
			return;
		}
		LL_ADC_ClearFlag_AWD1(adcHandle);

		state = ResultStatus::ready;

		CallInterrupt(Irq::Watchdog);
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





	virtual ResultStatus InjectedInitialization(uint8) override {
		return ResultStatus::notSupported;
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

		if (LL_ADC_REG_IsTriggerSourceSWStart(adcHandle)) {
			LL_ADC_REG_StartConversionSWStart(adcHandle);
		}

		ResultStatus status = ResultStatus::ok;

		for (uint16 i = 0; i < count && status == ResultStatus::ok; i++) {
			uint64 tickStart = System::GetTick();

			while (!LL_ADC_IsActiveFlag_EOCS(adcHandle)) {
				if (Ticks::Exceeded(System::GetTick(), tickStart, static_cast<uint64>(timeout))) {
					status = ResultStatus::timeout;
					break;
				}
			}

			if (status != ResultStatus::ok) {
				break;
			}

			LL_ADC_ClearFlag_EOCS(adcHandle);
			uint16 value = ReadConversionData();

			buffer[0] = static_cast<uint8>(value & 0xFF);
			if (bytes == 2) {
				buffer[1] = static_cast<uint8>(value >> 8);
			}
			buffer += bytes;
		}

		state = ResultStatus::ready;
		return status;
	}





	virtual ResultStatus ReadByteArrayAsync(uint8 *buffer, uint16 size) override {
		// A size below one result would make dataNeed zero, and the first conversion would then write past the buffer.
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


		LL_ADC_ClearFlag_EOCS(adcHandle);
		LL_ADC_ClearFlag_OVR(adcHandle);

		LL_ADC_EnableIT_EOCS(adcHandle);
		LL_ADC_EnableIT_OVR(adcHandle);


		if (LL_ADC_REG_IsTriggerSourceSWStart(adcHandle)) {
			LL_ADC_REG_StartConversionSWStart(adcHandle);
		}

		return ResultStatus::ok;
	}



	virtual Result<uint32> SetInjectedChannel(const InjecteChannel &, uint8) override {
		return { ResultStatus::notSupported };
	}



	virtual Result<uint32> SetRegularChannel(const RegularChannel &channel, uint8 rank) override {
		uint32 outSamplingTimeNs = 0;
		uint32 samplingTime = CastSamplingTime(channel.maxSamplingTimeNs, outSamplingTimeNs);

		LL_ADC_REG_SetSequencerRanks(adcHandle, CastRank(rank), CastChannel(channel.channel));
		LL_ADC_SetChannelSamplingTime(adcHandle, CastChannel(channel.channel), samplingTime);

		return Ok<uint32>(outSamplingTimeNs);
	}



private:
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
