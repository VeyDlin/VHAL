#pragma once
// Register model of the F1 ADC (RM0008 section 11.12) for the host tests. It has the register struct, the bits and the LL
// functions and constants that ADCAdapterF1.h reaches, under the F1 names. ADC1 and ADC2 are two instances. The model acts as
// the part does where the adapter depends on it: a software start sets the end-of-conversion flags at once, a read of the
// regular data register clears the regular end flag (RM0008 11.12.1), and the calibration bits CAL and RSTCAL are cleared by
// the part once their work is done (RM0008 11.4). simCalibrationStalls keeps them set, so a test can see the timeout. The
// LL constants of the trigger, sequence and rank macros are the model's own encodings, except where the value is the register
// field, which is the real one. A test includes this header before its port header.
#include <VHAL.h>


// The register bits the model and the adapter read or write (RM0008 section 11.12, the values of stm32f103xb.h).
#define ADC_SR_AWD       (0x1UL << 0)
#define ADC_SR_EOS       (0x1UL << 1)
#define ADC_SR_JEOS      (0x1UL << 2)
#define ADC_SR_JSTRT     (0x1UL << 3)
#define ADC_SR_STRT      (0x1UL << 4)

#define ADC_CR1_AWDCH    (0x1FUL << 0)
#define ADC_CR1_EOSIE    (0x1UL << 5)
#define ADC_CR1_AWDIE    (0x1UL << 6)
#define ADC_CR1_JEOSIE   (0x1UL << 7)
#define ADC_CR1_SCAN     (0x1UL << 8)
#define ADC_CR1_AWDSGL   (0x1UL << 9)
#define ADC_CR1_JAUTO    (0x1UL << 10)
#define ADC_CR1_DUALMOD  (0xFUL << 16)
#define ADC_CR1_JAWDEN   (0x1UL << 22)
#define ADC_CR1_AWDEN    (0x1UL << 23)

#define ADC_CR2_ADON     (0x1UL << 0)
#define ADC_CR2_CONT     (0x1UL << 1)
#define ADC_CR2_CAL      (0x1UL << 2)
#define ADC_CR2_RSTCAL   (0x1UL << 3)
#define ADC_CR2_DMA      (0x1UL << 8)
#define ADC_CR2_ALIGN    (0x1UL << 11)
#define ADC_CR2_JEXTSEL  (0x7UL << 12)
#define ADC_CR2_JEXTTRIG (0x1UL << 15)
#define ADC_CR2_EXTSEL   (0x7UL << 17)
#define ADC_CR2_EXTTRIG  (0x1UL << 20)
#define ADC_CR2_JSWSTART (0x1UL << 21)
#define ADC_CR2_SWSTART  (0x1UL << 22)
#define ADC_CR2_TSVREFE  (0x1UL << 23)

#define ADC_SQR1_L       (0xFUL << 20)
#define ADC_JSQR_JL      (0x3UL << 20)
#define ADC_HTR_HT       (0xFFFUL << 0)
#define ADC_LTR_LT       (0xFFFUL << 0)


// CR2 of the model. The part clears CAL and RSTCAL once their work is done, so the model clears them on the read after they
// are set: the first read sees them set, and the next one sees them clear. simCalibrationStalls keeps them set on every read.
inline bool simCalibrationStalls = false;


class SimCr2 {
public:
	SimCr2 &operator=(uint32 val) {
		value = val;
		return *this;
	}


	SimCr2 &operator|=(uint32 val) {
		value |= val;
		return *this;
	}


	SimCr2 &operator&=(uint32 val) {
		value &= val;
		return *this;
	}


	operator uint32() const {
		SimStepTick();
		uint32 seen = value;
		if (!simCalibrationStalls) {
			value &= ~(ADC_CR2_CAL | ADC_CR2_RSTCAL);
		}
		return seen;
	}


private:
	mutable uint32 value = 0;
};


struct ADC_TypeDef {
	uint32 SR = 0;
	uint32 CR1 = 0;
	SimCr2 CR2;
	uint32 SMPR1 = 0;
	uint32 SMPR2 = 0;
	uint32 JOFR1 = 0;
	uint32 JOFR2 = 0;
	uint32 JOFR3 = 0;
	uint32 JOFR4 = 0;
	uint32 HTR = 0;
	uint32 LTR = 0;
	uint32 SQR1 = 0;
	uint32 SQR2 = 0;
	uint32 SQR3 = 0;
	uint32 JSQR = 0;
	uint32 JDR[4] = { 0, 0, 0, 0 };
	uint32 DR = 0;
};


inline ADC_TypeDef simAdc1;
inline ADC_TypeDef simAdc2;
#define ADC1 (&simAdc1)
#define ADC2 (&simAdc2)


// The trigger sources of the regular group (EXTSEL, RM0008 Table 67) and of the injected group (JEXTSEL, Table 68).
#define LL_ADC_REG_TRIG_EXT_TIM1_CH1      (0x0UL << 17)
#define LL_ADC_REG_TRIG_EXT_TIM1_CH2      (0x1UL << 17)
#define LL_ADC_REG_TRIG_EXT_TIM1_CH3      (0x2UL << 17)
#define LL_ADC_REG_TRIG_EXT_TIM2_CH2      (0x3UL << 17)
#define LL_ADC_REG_TRIG_EXT_TIM3_TRGO     (0x4UL << 17)
#define LL_ADC_REG_TRIG_EXT_TIM4_CH4      (0x5UL << 17)
#define LL_ADC_REG_TRIG_EXT_EXTI_LINE11   (0x6UL << 17)
#define LL_ADC_REG_TRIG_SOFTWARE          (0x7UL << 17)
#define LL_ADC_REG_TRIG_EXT_RISING        ADC_CR2_EXTTRIG

#define LL_ADC_INJ_TRIG_EXT_TIM1_TRGO     (0x0UL << 12)
#define LL_ADC_INJ_TRIG_EXT_TIM1_CH4      (0x1UL << 12)
#define LL_ADC_INJ_TRIG_EXT_TIM2_TRGO     (0x2UL << 12)
#define LL_ADC_INJ_TRIG_EXT_TIM2_CH1      (0x3UL << 12)
#define LL_ADC_INJ_TRIG_EXT_TIM3_CH4      (0x4UL << 12)
#define LL_ADC_INJ_TRIG_EXT_TIM4_TRGO     (0x5UL << 12)
#define LL_ADC_INJ_TRIG_EXT_EXTI_LINE15   (0x6UL << 12)
#define LL_ADC_INJ_TRIG_SOFTWARE          (0x7UL << 12)
#define LL_ADC_INJ_TRIG_EXT_RISING        ADC_CR2_JEXTTRIG


#define LL_ADC_RESOLUTION_12B             0x00000000U
#define LL_ADC_DATA_ALIGN_RIGHT           0x00000000U
#define LL_ADC_DATA_ALIGN_LEFT            (ADC_CR2_ALIGN)
#define LL_ADC_SEQ_SCAN_DISABLE           0x00000000U
#define LL_ADC_SEQ_SCAN_ENABLE            (ADC_CR1_SCAN)
#define LL_ADC_REG_CONV_SINGLE            0x00000000U
#define LL_ADC_REG_CONV_CONTINUOUS        (ADC_CR2_CONT)
#define LL_ADC_REG_DMA_TRANSFER_NONE      0x00000000U
#define LL_ADC_REG_DMA_TRANSFER_UNLIMITED (ADC_CR2_DMA)
#define LL_ADC_DMA_REG_REGULAR_DATA       0x00000000U


// The regular sequence length (L of SQR1, the field value is the number of ranks minus one) and the injected length (JL).
#define LL_ADC_REG_SEQ_SCAN_DISABLE       0x00000000U
#define LL_ADC_REG_SEQ_SCAN_ENABLE_2RANKS (0x1UL << 20)
#define LL_ADC_REG_SEQ_SCAN_ENABLE_3RANKS (0x2UL << 20)
#define LL_ADC_REG_SEQ_SCAN_ENABLE_4RANKS (0x3UL << 20)
#define LL_ADC_REG_SEQ_SCAN_ENABLE_5RANKS (0x4UL << 20)
#define LL_ADC_REG_SEQ_SCAN_ENABLE_6RANKS (0x5UL << 20)
#define LL_ADC_REG_SEQ_SCAN_ENABLE_7RANKS (0x6UL << 20)
#define LL_ADC_REG_SEQ_SCAN_ENABLE_8RANKS (0x7UL << 20)
#define LL_ADC_REG_SEQ_SCAN_ENABLE_9RANKS (0x8UL << 20)
#define LL_ADC_REG_SEQ_SCAN_ENABLE_10RANKS (0x9UL << 20)
#define LL_ADC_REG_SEQ_SCAN_ENABLE_11RANKS (0xAUL << 20)
#define LL_ADC_REG_SEQ_SCAN_ENABLE_12RANKS (0xBUL << 20)
#define LL_ADC_REG_SEQ_SCAN_ENABLE_13RANKS (0xCUL << 20)
#define LL_ADC_REG_SEQ_SCAN_ENABLE_14RANKS (0xDUL << 20)
#define LL_ADC_REG_SEQ_SCAN_ENABLE_15RANKS (0xEUL << 20)
#define LL_ADC_REG_SEQ_SCAN_ENABLE_16RANKS (0xFUL << 20)
#define LL_ADC_INJ_SEQ_SCAN_DISABLE       0x00000000U
#define LL_ADC_INJ_SEQ_SCAN_ENABLE_2RANKS (0x1UL << 20)
#define LL_ADC_INJ_SEQ_SCAN_ENABLE_3RANKS (0x2UL << 20)
#define LL_ADC_INJ_SEQ_SCAN_ENABLE_4RANKS (0x3UL << 20)


// Ranks and channels are the model's own numbers: rank n is the n-th position of the group, and channel n is input n.
#define LL_ADC_REG_RANK_1  1U
#define LL_ADC_REG_RANK_2  2U
#define LL_ADC_REG_RANK_3  3U
#define LL_ADC_REG_RANK_4  4U
#define LL_ADC_REG_RANK_5  5U
#define LL_ADC_REG_RANK_6  6U
#define LL_ADC_REG_RANK_7  7U
#define LL_ADC_REG_RANK_8  8U
#define LL_ADC_REG_RANK_9  9U
#define LL_ADC_REG_RANK_10 10U
#define LL_ADC_REG_RANK_11 11U
#define LL_ADC_REG_RANK_12 12U
#define LL_ADC_REG_RANK_13 13U
#define LL_ADC_REG_RANK_14 14U
#define LL_ADC_REG_RANK_15 15U
#define LL_ADC_REG_RANK_16 16U

#define LL_ADC_INJ_RANK_1  1U
#define LL_ADC_INJ_RANK_2  2U
#define LL_ADC_INJ_RANK_3  3U
#define LL_ADC_INJ_RANK_4  4U

#define LL_ADC_CHANNEL_0   0U
#define LL_ADC_CHANNEL_1   1U
#define LL_ADC_CHANNEL_2   2U
#define LL_ADC_CHANNEL_3   3U
#define LL_ADC_CHANNEL_4   4U
#define LL_ADC_CHANNEL_5   5U
#define LL_ADC_CHANNEL_6   6U
#define LL_ADC_CHANNEL_7   7U
#define LL_ADC_CHANNEL_8   8U
#define LL_ADC_CHANNEL_9   9U
#define LL_ADC_CHANNEL_10  10U
#define LL_ADC_CHANNEL_11  11U
#define LL_ADC_CHANNEL_12  12U
#define LL_ADC_CHANNEL_13  13U
#define LL_ADC_CHANNEL_14  14U
#define LL_ADC_CHANNEL_15  15U
#define LL_ADC_CHANNEL_16  16U
#define LL_ADC_CHANNEL_17  17U


// The sampling time field SMP of SMPR (the value is the field, as the part encodes it, RM0008 11.12.4).
#define LL_ADC_SAMPLINGTIME_1CYCLE_5    0x0U
#define LL_ADC_SAMPLINGTIME_7CYCLES_5   0x1U
#define LL_ADC_SAMPLINGTIME_13CYCLES_5  0x2U
#define LL_ADC_SAMPLINGTIME_28CYCLES_5  0x3U
#define LL_ADC_SAMPLINGTIME_41CYCLES_5  0x4U
#define LL_ADC_SAMPLINGTIME_55CYCLES_5  0x5U
#define LL_ADC_SAMPLINGTIME_71CYCLES_5  0x6U
#define LL_ADC_SAMPLINGTIME_239CYCLES_5 0x7U

#define LL_ADC_AWD_THRESHOLD_HIGH       0x1U
#define LL_ADC_AWD_THRESHOLD_LOW        0x0U


inline void LL_ADC_Enable(ADC_TypeDef *ADCx) {
	ADCx->CR2 |= ADC_CR2_ADON;
}


inline void LL_ADC_Disable(ADC_TypeDef *ADCx) {
	ADCx->CR2 &= ~ADC_CR2_ADON;
}


inline uint32 LL_ADC_IsEnabled(ADC_TypeDef *ADCx) {
	return (ADCx->CR2 & ADC_CR2_ADON) == ADC_CR2_ADON ? 1U : 0U;
}


inline void LL_ADC_StartCalibration(ADC_TypeDef *ADCx) {
	ADCx->CR2 |= ADC_CR2_CAL;
}


inline uint32 LL_ADC_IsCalibrationOnGoing(ADC_TypeDef *ADCx) {
	return (ADCx->CR2 & ADC_CR2_CAL) == ADC_CR2_CAL ? 1U : 0U;
}


inline void LL_ADC_SetSequencersScanMode(ADC_TypeDef *ADCx, uint32 ScanMode) {
	ADCx->CR1 = (ADCx->CR1 & ~ADC_CR1_SCAN) | ScanMode;
}


inline void LL_ADC_SetDataAlignment(ADC_TypeDef *ADCx, uint32 DataAlignment) {
	ADCx->CR2 &= ~ADC_CR2_ALIGN;
	ADCx->CR2 |= DataAlignment;
}


inline void LL_ADC_REG_SetTriggerSource(ADC_TypeDef *ADCx, uint32 TriggerSource) {
	ADCx->CR2 &= ~ADC_CR2_EXTSEL;
	ADCx->CR2 |= TriggerSource & ADC_CR2_EXTSEL;
}


inline uint32 LL_ADC_REG_IsTriggerSourceSWStart(ADC_TypeDef *ADCx) {
	return (static_cast<uint32>(ADCx->CR2) & ADC_CR2_EXTSEL) == LL_ADC_REG_TRIG_SOFTWARE ? 1U : 0U;
}


inline void LL_ADC_REG_SetSequencerLength(ADC_TypeDef *ADCx, uint32 SequencerNbRanks) {
	ADCx->SQR1 = (ADCx->SQR1 & ~ADC_SQR1_L) | SequencerNbRanks;
}


// Writes the regular rank: ranks 1 to 6 are in SQR3, 7 to 12 in SQR2 and 13 to 16 in SQR1, five bits each (RM0008 11.12.9 to 11.12.11).
inline void LL_ADC_REG_SetSequencerRanks(ADC_TypeDef *ADCx, uint32 Rank, uint32 Channel) {
	uint32 *reg = &ADCx->SQR3;
	uint32 shift = (Rank - 1U) * 5U;
	if (Rank >= 13U) {
		reg = &ADCx->SQR1;
		shift = (Rank - 13U) * 5U;
	} else if (Rank >= 7U) {
		reg = &ADCx->SQR2;
		shift = (Rank - 7U) * 5U;
	}

	*reg = (*reg & ~(0x1FUL << shift)) | ((Channel & 0x1FUL) << shift);
}


inline void LL_ADC_REG_SetContinuousMode(ADC_TypeDef *ADCx, uint32 Continuous) {
	ADCx->CR2 = (static_cast<uint32>(ADCx->CR2) & ~ADC_CR2_CONT) | Continuous;
}


inline void LL_ADC_REG_SetDMATransfer(ADC_TypeDef *ADCx, uint32 DMATransfer) {
	ADCx->CR2 = (static_cast<uint32>(ADCx->CR2) & ~ADC_CR2_DMA) | DMATransfer;
}


// A software start sets the regular start and end flags at once, as a conversion that has finished.
inline void LL_ADC_REG_StartConversionSWStart(ADC_TypeDef *ADCx) {
	ADCx->CR2 |= ADC_CR2_SWSTART | ADC_CR2_EXTTRIG;
	ADCx->SR |= ADC_SR_STRT | ADC_SR_EOS;
}


// An external trigger is armed by setting its edge bit (RM0008 11.7). The conversion then starts on the event, which the test
// sets by hand.
inline void LL_ADC_REG_StartConversionExtTrig(ADC_TypeDef *ADCx, uint32 ExternalTriggerEdge) {
	ADCx->CR2 |= ExternalTriggerEdge;
}


// Reading the regular data register clears the end-of-conversion flag (RM0008 11.12.1).
inline uint16 LL_ADC_REG_ReadConversionData12(ADC_TypeDef *ADCx) {
	ADCx->SR &= ~ADC_SR_EOS;
	return static_cast<uint16>(ADCx->DR & 0xFFFU);
}


inline void LL_ADC_INJ_SetTriggerSource(ADC_TypeDef *ADCx, uint32 TriggerSource) {
	ADCx->CR2 &= ~ADC_CR2_JEXTSEL;
	ADCx->CR2 |= TriggerSource & ADC_CR2_JEXTSEL;
}


inline void LL_ADC_INJ_SetSequencerLength(ADC_TypeDef *ADCx, uint32 SequencerNbRanks) {
	ADCx->JSQR = (ADCx->JSQR & ~ADC_JSQR_JL) | SequencerNbRanks;
}


// The injected ranks are JSQ1 at bits 4 to 0 up to JSQ4 at bits 19 to 15 (RM0008 11.12.12).
inline void LL_ADC_INJ_SetSequencerRanks(ADC_TypeDef *ADCx, uint32 Rank, uint32 Channel) {
	uint32 shift = (Rank - 1U) * 5U;
	ADCx->JSQR = (ADCx->JSQR & ~(0x1FUL << shift)) | ((Channel & 0x1FUL) << shift);
}


inline void LL_ADC_INJ_StartConversionSWStart(ADC_TypeDef *ADCx) {
	ADCx->CR2 |= ADC_CR2_JSWSTART;
	ADCx->SR |= ADC_SR_JSTRT | ADC_SR_JEOS;
}


inline void LL_ADC_INJ_StartConversionExtTrig(ADC_TypeDef *ADCx, uint32 ExternalTriggerEdge) {
	ADCx->CR2 |= ExternalTriggerEdge;
}


inline uint16 LL_ADC_INJ_ReadConversionData12(ADC_TypeDef *ADCx, uint32 Rank) {
	return static_cast<uint16>(ADCx->JDR[Rank - 1U] & 0xFFFU);
}


// The sampling time of a channel: channels 0 to 9 are in SMPR2 and 10 to 17 in SMPR1, three bits each (RM0008 11.12.4, 11.12.5).
inline void LL_ADC_SetChannelSamplingTime(ADC_TypeDef *ADCx, uint32 Channel, uint32 SamplingTime) {
	uint32 *reg = &ADCx->SMPR2;
	uint32 shift = Channel * 3U;
	if (Channel >= 10U) {
		reg = &ADCx->SMPR1;
		shift = (Channel - 10U) * 3U;
	}

	*reg = (*reg & ~(0x7UL << shift)) | ((SamplingTime & 0x7UL) << shift);
}


inline void LL_ADC_SetAnalogWDThresholds(ADC_TypeDef *ADCx, uint32 AWDThresholdsHighLow, uint32 AWDThresholdValue) {
	if (AWDThresholdsHighLow == LL_ADC_AWD_THRESHOLD_HIGH) {
		ADCx->HTR = AWDThresholdValue & ADC_HTR_HT;
	} else {
		ADCx->LTR = AWDThresholdValue & ADC_LTR_LT;
	}
}


inline void LL_ADC_EnableIT_EOS(ADC_TypeDef *ADCx) { ADCx->CR1 |= ADC_CR1_EOSIE; }
inline void LL_ADC_EnableIT_JEOS(ADC_TypeDef *ADCx) { ADCx->CR1 |= ADC_CR1_JEOSIE; }
inline void LL_ADC_EnableIT_AWD1(ADC_TypeDef *ADCx) { ADCx->CR1 |= ADC_CR1_AWDIE; }
inline void LL_ADC_DisableIT_EOS(ADC_TypeDef *ADCx) { ADCx->CR1 &= ~ADC_CR1_EOSIE; }
inline void LL_ADC_DisableIT_JEOS(ADC_TypeDef *ADCx) { ADCx->CR1 &= ~ADC_CR1_JEOSIE; }
inline void LL_ADC_DisableIT_AWD1(ADC_TypeDef *ADCx) { ADCx->CR1 &= ~ADC_CR1_AWDIE; }


inline uint32 LL_ADC_IsEnabledIT_EOS(ADC_TypeDef *ADCx) { return (ADCx->CR1 & ADC_CR1_EOSIE) != 0 ? 1U : 0U; }
inline uint32 LL_ADC_IsEnabledIT_JEOS(ADC_TypeDef *ADCx) { return (ADCx->CR1 & ADC_CR1_JEOSIE) != 0 ? 1U : 0U; }
inline uint32 LL_ADC_IsEnabledIT_AWD1(ADC_TypeDef *ADCx) { return (ADCx->CR1 & ADC_CR1_AWDIE) != 0 ? 1U : 0U; }


// A flag read advances the tick (SimTick.h), since a wait loop reads the flag on every pass, so a wait ends by its timeout.
inline uint32 LL_ADC_IsActiveFlag_EOS(ADC_TypeDef *ADCx) {
	SimStepTick();
	return (ADCx->SR & ADC_SR_EOS) != 0 ? 1U : 0U;
}


inline uint32 LL_ADC_IsActiveFlag_JEOS(ADC_TypeDef *ADCx) {
	SimStepTick();
	return (ADCx->SR & ADC_SR_JEOS) != 0 ? 1U : 0U;
}


inline uint32 LL_ADC_IsActiveFlag_AWD1(ADC_TypeDef *ADCx) {
	SimStepTick();
	return (ADCx->SR & ADC_SR_AWD) != 0 ? 1U : 0U;
}
inline void LL_ADC_ClearFlag_EOS(ADC_TypeDef *ADCx) { ADCx->SR &= ~ADC_SR_EOS; }
inline void LL_ADC_ClearFlag_JEOS(ADC_TypeDef *ADCx) { ADCx->SR &= ~ADC_SR_JEOS; }
inline void LL_ADC_ClearFlag_AWD1(ADC_TypeDef *ADCx) { ADCx->SR &= ~ADC_SR_AWD; }
