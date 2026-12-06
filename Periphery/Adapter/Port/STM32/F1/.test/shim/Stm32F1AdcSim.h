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
#define ADC_SR_AWD       (0x1U << 0)
#define ADC_SR_EOS       (0x1U << 1)
#define ADC_SR_JEOS      (0x1U << 2)
#define ADC_SR_JSTRT     (0x1U << 3)
#define ADC_SR_STRT      (0x1U << 4)

#define ADC_CR1_AWDCH    (0x1FU << 0)
#define ADC_CR1_EOSIE    (0x1U << 5)
#define ADC_CR1_AWDIE    (0x1U << 6)
#define ADC_CR1_JEOSIE   (0x1U << 7)
#define ADC_CR1_SCAN     (0x1U << 8)
#define ADC_CR1_AWDSGL   (0x1U << 9)
#define ADC_CR1_JAUTO    (0x1U << 10)
#define ADC_CR1_DISCEN   (0x1U << 11)
#define ADC_CR1_JDISCEN  (0x1U << 12)
#define ADC_CR1_DISCNUM  (0x7U << 13)
#define ADC_CR1_DUALMOD  (0xFU << 16)
#define ADC_CR1_JAWDEN   (0x1U << 22)
#define ADC_CR1_AWDEN    (0x1U << 23)

#define ADC_CR2_ADON     (0x1U << 0)
#define ADC_CR2_CONT     (0x1U << 1)
#define ADC_CR2_CAL      (0x1U << 2)
#define ADC_CR2_RSTCAL   (0x1U << 3)
#define ADC_CR2_DMA      (0x1U << 8)
#define ADC_CR2_ALIGN    (0x1U << 11)
#define ADC_CR2_JEXTSEL  (0x7U << 12)
#define ADC_CR2_JEXTTRIG (0x1U << 15)
#define ADC_CR2_EXTSEL   (0x7U << 17)
#define ADC_CR2_EXTTRIG  (0x1U << 20)
#define ADC_CR2_JSWSTART (0x1U << 21)
#define ADC_CR2_SWSTART  (0x1U << 22)
#define ADC_CR2_TSVREFE  (0x1U << 23)

#define ADC_SQR1_L       (0xFU << 20)
#define ADC_JSQR_JL      (0x3U << 20)
#define ADC_HTR_HT       (0xFFFU << 0)
#define ADC_LTR_LT       (0xFFFU << 0)

// Field masks of the sequence, sampling and offset registers, with the values of the F1 device header.
#define ADC_JOFR1_JOFFSET1 (0x00000FFFU)
#define ADC_JOFR2_JOFFSET2 (0x00000FFFU)
#define ADC_JOFR3_JOFFSET3 (0x00000FFFU)
#define ADC_JOFR4_JOFFSET4 (0x00000FFFU)
#define ADC_JSQR_JSQ1 (0x0000001FU)
#define ADC_JSQR_JSQ2 (0x000003E0U)
#define ADC_JSQR_JSQ3 (0x00007C00U)
#define ADC_JSQR_JSQ4 (0x000F8000U)
#define ADC_SMPR1_SMP10 (0x00000007U)
#define ADC_SMPR1_SMP11 (0x00000038U)
#define ADC_SMPR1_SMP12 (0x000001C0U)
#define ADC_SMPR1_SMP13 (0x00000E00U)
#define ADC_SMPR1_SMP14 (0x00007000U)
#define ADC_SMPR1_SMP15 (0x00038000U)
#define ADC_SMPR1_SMP16 (0x001C0000U)
#define ADC_SMPR1_SMP17 (0x00E00000U)
#define ADC_SMPR2_SMP0 (0x00000007U)
#define ADC_SMPR2_SMP1 (0x00000038U)
#define ADC_SMPR2_SMP2 (0x000001C0U)
#define ADC_SMPR2_SMP3 (0x00000E00U)
#define ADC_SMPR2_SMP4 (0x00007000U)
#define ADC_SMPR2_SMP5 (0x00038000U)
#define ADC_SMPR2_SMP6 (0x001C0000U)
#define ADC_SMPR2_SMP7 (0x00E00000U)
#define ADC_SMPR2_SMP8 (0x07000000U)
#define ADC_SMPR2_SMP9 (0x38000000U)
#define ADC_SQR1_SQ13 (0x0000001FU)
#define ADC_SQR1_SQ14 (0x000003E0U)
#define ADC_SQR1_SQ15 (0x00007C00U)
#define ADC_SQR1_SQ16 (0x000F8000U)
#define ADC_SQR2_SQ7 (0x0000001FU)
#define ADC_SQR2_SQ8 (0x000003E0U)
#define ADC_SQR2_SQ9 (0x00007C00U)
#define ADC_SQR2_SQ10 (0x000F8000U)
#define ADC_SQR2_SQ11 (0x01F00000U)
#define ADC_SQR2_SQ12 (0x3E000000U)
#define ADC_SQR3_SQ1 (0x0000001FU)
#define ADC_SQR3_SQ2 (0x000003E0U)
#define ADC_SQR3_SQ3 (0x00007C00U)
#define ADC_SQR3_SQ4 (0x000F8000U)
#define ADC_SQR3_SQ5 (0x01F00000U)
#define ADC_SQR3_SQ6 (0x3E000000U)


// CR2 of the model. The part clears CAL and RSTCAL once their work is done, so the model clears them on the read after they
// are set: the first read sees them set, and the next one sees them clear. simCalibrationStalls keeps them set on every read.
inline bool simCalibrationStalls = false;

// The regular conversions the model starts by a CR2 write. RM0008 11.12.3, ADON: "Conversion starts when this bit holds a value of
// 1 and a 1 is written to it", and "If any other bit apart from ADON is changed at the same time, then conversion is not
// triggered". So a write that keeps ADON at 1 and changes no bit at all starts one, which is what a read-modify-write of CR2
// with nothing to change does.
inline uint32 simRegularStartsFromAdonWrite = 0;


class SimCr2 {
public:
	SimCr2 &operator=(uint32 val) {
		WriteCr2(val);
		return *this;
	}


	SimCr2 &operator|=(uint32 val) {
		WriteCr2(value | val);
		return *this;
	}


	SimCr2 &operator&=(uint32 val) {
		WriteCr2(value & val);
		return *this;
	}


private:
	// Counts the start of RM0008 11.12.3 when ADON is on and the write changes nothing, then stores the value.
	void WriteCr2(uint32 val) {
		if ((value & ADC_CR2_ADON) != 0U && val == value) {
			simRegularStartsFromAdonWrite++;
		}
		value = val;
	}


public:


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
// ADC3 exists on the high-density and XL-density parts (RM0008 13.3.7, Table 79, footnote 1).
inline ADC_TypeDef simAdc3;
#define ADC1 (&simAdc1)
#define ADC2 (&simAdc2)
#define ADC3 (&simAdc3)


// The trigger sources of the regular group (EXTSEL, RM0008 Table 67) and of the injected group (JEXTSEL, Table 68).
#define LL_ADC_REG_TRIG_EXT_TIM1_CH1      (0x0U << 17)
#define LL_ADC_REG_TRIG_EXT_TIM1_CH2      (0x1U << 17)
#define LL_ADC_REG_TRIG_EXT_TIM1_CH3      (0x2U << 17)
#define LL_ADC_REG_TRIG_EXT_TIM2_CH2      (0x3U << 17)
#define LL_ADC_REG_TRIG_EXT_TIM3_TRGO     (0x4U << 17)
#define LL_ADC_REG_TRIG_EXT_TIM4_CH4      (0x5U << 17)
#define LL_ADC_REG_TRIG_EXT_EXTI_LINE11   (0x6U << 17)
#define LL_ADC_REG_TRIG_SOFTWARE          (0x7U << 17)
#define LL_ADC_REG_TRIG_EXT_RISING        ADC_CR2_EXTTRIG

#define LL_ADC_INJ_TRIG_EXT_TIM1_TRGO     (0x0U << 12)
#define LL_ADC_INJ_TRIG_EXT_TIM1_CH4      (0x1U << 12)
#define LL_ADC_INJ_TRIG_EXT_TIM2_TRGO     (0x2U << 12)
#define LL_ADC_INJ_TRIG_EXT_TIM2_CH1      (0x3U << 12)
#define LL_ADC_INJ_TRIG_EXT_TIM3_CH4      (0x4U << 12)
#define LL_ADC_INJ_TRIG_EXT_TIM4_TRGO     (0x5U << 12)
#define LL_ADC_INJ_TRIG_EXT_EXTI_LINE15   (0x6U << 12)
#define LL_ADC_INJ_TRIG_SOFTWARE          (0x7U << 12)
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
#define LL_ADC_REG_SEQ_SCAN_ENABLE_2RANKS (0x1U << 20)
#define LL_ADC_REG_SEQ_SCAN_ENABLE_3RANKS (0x2U << 20)
#define LL_ADC_REG_SEQ_SCAN_ENABLE_4RANKS (0x3U << 20)
#define LL_ADC_REG_SEQ_SCAN_ENABLE_5RANKS (0x4U << 20)
#define LL_ADC_REG_SEQ_SCAN_ENABLE_6RANKS (0x5U << 20)
#define LL_ADC_REG_SEQ_SCAN_ENABLE_7RANKS (0x6U << 20)
#define LL_ADC_REG_SEQ_SCAN_ENABLE_8RANKS (0x7U << 20)
#define LL_ADC_REG_SEQ_SCAN_ENABLE_9RANKS (0x8U << 20)
#define LL_ADC_REG_SEQ_SCAN_ENABLE_10RANKS (0x9U << 20)
#define LL_ADC_REG_SEQ_SCAN_ENABLE_11RANKS (0xAU << 20)
#define LL_ADC_REG_SEQ_SCAN_ENABLE_12RANKS (0xBU << 20)
#define LL_ADC_REG_SEQ_SCAN_ENABLE_13RANKS (0xCU << 20)
#define LL_ADC_REG_SEQ_SCAN_ENABLE_14RANKS (0xDU << 20)
#define LL_ADC_REG_SEQ_SCAN_ENABLE_15RANKS (0xEU << 20)
#define LL_ADC_REG_SEQ_SCAN_ENABLE_16RANKS (0xFU << 20)
#define LL_ADC_INJ_SEQ_SCAN_DISABLE       0x00000000U
#define LL_ADC_INJ_SEQ_SCAN_ENABLE_2RANKS (0x1U << 20)
#define LL_ADC_INJ_SEQ_SCAN_ENABLE_3RANKS (0x2U << 20)
#define LL_ADC_INJ_SEQ_SCAN_ENABLE_4RANKS (0x3U << 20)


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


// The field setters are one MODIFY_REG each in the LL header (stm32f1xx_ll_adc.h, rmtoll CR2 ALIGN, EXTSEL and JEXTSEL), so the
// model writes the register once, as the part is written: a clear and a set in two writes would be two writes to the part.
inline void LL_ADC_SetDataAlignment(ADC_TypeDef *ADCx, uint32 DataAlignment) {
	ADCx->CR2 = (static_cast<uint32>(ADCx->CR2) & ~ADC_CR2_ALIGN) | DataAlignment;
}


inline void LL_ADC_REG_SetTriggerSource(ADC_TypeDef *ADCx, uint32 TriggerSource) {
	ADCx->CR2 = (static_cast<uint32>(ADCx->CR2) & ~ADC_CR2_EXTSEL) | (TriggerSource & ADC_CR2_EXTSEL);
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

	*reg = (*reg & ~(0x1FU << shift)) | ((Channel & 0x1FU) << shift);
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


// A trigger event on the external source of the regular group (EXTSEL). RM0008 11.12.3, EXTTRIG: "0: Conversion on external event
// disabled", so the event converts only while EXTTRIG and ADON are both set, and it then ends the conversion as a software start
// does: the end-of-conversion flag is set and the result is in DR. An event while EXTTRIG is clear changes nothing and returns false.
inline bool SimRegularTriggerEvent(ADC_TypeDef *ADCx, uint16 value) {
	uint32 cr2 = static_cast<uint32>(ADCx->CR2);
	if ((cr2 & (ADC_CR2_ADON | ADC_CR2_EXTTRIG)) != (ADC_CR2_ADON | ADC_CR2_EXTTRIG)) {
		return false;
	}

	ADCx->SR |= ADC_SR_STRT | ADC_SR_EOS;
	ADCx->DR = value & 0xFFFU;
	return true;
}


// A scripted external event for a blocking read, which waits in the flag reads and cannot be called by the test. The event fires on
// the simExternalEventAfterFlagReads-th end-of-conversion flag read of the instance, and 0 disables it.
inline uint32 simExternalEventAfterFlagReads = 0;
inline uint16 simExternalEventValue = 0;


// The address the DMA reads for the regular data: the ADC_DR register (RM0008 11.12.14).
inline uint32 LL_ADC_DMA_GetRegAddr(ADC_TypeDef *ADCx, uint32) {
	return static_cast<uint32>(reinterpret_cast<uintptr_t>(&ADCx->DR));
}


// Reading the regular data register clears the end-of-conversion flag (RM0008 11.12.1).
inline uint16 LL_ADC_REG_ReadConversionData12(ADC_TypeDef *ADCx) {
	ADCx->SR &= ~ADC_SR_EOS;
	return static_cast<uint16>(ADCx->DR & 0xFFFU);
}


inline void LL_ADC_INJ_SetTriggerSource(ADC_TypeDef *ADCx, uint32 TriggerSource) {
	ADCx->CR2 = (static_cast<uint32>(ADCx->CR2) & ~ADC_CR2_JEXTSEL) | (TriggerSource & ADC_CR2_JEXTSEL);
}


inline void LL_ADC_INJ_SetSequencerLength(ADC_TypeDef *ADCx, uint32 SequencerNbRanks) {
	ADCx->JSQR = (ADCx->JSQR & ~ADC_JSQR_JL) | SequencerNbRanks;
}


// The injected ranks are JSQ1 at bits 4 to 0 up to JSQ4 at bits 19 to 15 (RM0008 11.12.12).
inline void LL_ADC_INJ_SetSequencerRanks(ADC_TypeDef *ADCx, uint32 Rank, uint32 Channel) {
	uint32 shift = (Rank - 1U) * 5U;
	ADCx->JSQR = (ADCx->JSQR & ~(0x1FU << shift)) | ((Channel & 0x1FU) << shift);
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

	*reg = (*reg & ~(0x7U << shift)) | ((SamplingTime & 0x7U) << shift);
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
	if (simExternalEventAfterFlagReads != 0U && --simExternalEventAfterFlagReads == 0U) {
		SimRegularTriggerEvent(ADCx, simExternalEventValue);
	}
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
