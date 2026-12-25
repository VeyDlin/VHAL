#pragma once
// Register model of the F4 ADC for the host tests. It has the LL functions and constants that AdcAdapterF4.h reaches, and
// nothing else. Most constants are plain zeros, which the paths under test do not depend on. The regular trigger constants are
// the exception: they are the real values from the ST LL header (lines 655 to 680), and the CR2 register holds EXTSEL and EXTEN as
// the part does. The model holds the status flags, which the test sets by hand.
// A software start sets the end-of-conversion flag at once, and the result read is the DR register, which the test sets by hand.
#include <System/System.h>
#include <SimTick.h>
#include <Stm32F4ErrorStatusSim.h>
#include <cstdint>


struct ADC_TypeDef {
	uint32 CR1 = 0;
	uint32 CR2 = 0;
	uint32 SR = 0;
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


// The three instances. The device header names them ADC1, ADC2 and ADC3; the port compares its handle with them to pick the DMA
// stream of each (RM0090 Table 44). Each one has its own register model.
inline ADC_TypeDef simAdc1;
inline ADC_TypeDef simAdc2;
inline ADC_TypeDef simAdc3;

#define ADC1 (&simAdc1)
#define ADC2 (&simAdc2)
#define ADC3 (&simAdc3)


struct ADC_Common_TypeDef {
	uint32 CCR = 0;
};


// The common registers the test can read. The vendor's ADC macro names the common instance, so ADC->CCR reaches this object.
inline ADC_Common_TypeDef simAdcCommon;

#define ADC (&simAdcCommon)
#define __LL_ADC_COMMON_INSTANCE(adc)  (&simAdcCommon)


// Register bits. Each has the vendor's name and its bit position in the F4 device header (stm32f411xe.h).
#define ADC_SR_AWD       (0x1U << 0)
#define ADC_SR_EOC       (0x1U << 1)
#define ADC_SR_JEOC      (0x1U << 2)
#define ADC_SR_JSTRT     (0x1U << 3)
#define ADC_SR_STRT      (0x1U << 4)
#define ADC_SR_OVR       (0x1U << 5)

#define ADC_CR1_AWDCH    (0x1FU << 0)
#define ADC_CR1_EOCIE    (0x1U << 5)
#define ADC_CR1_AWDIE    (0x1U << 6)
#define ADC_CR1_JEOCIE   (0x1U << 7)
#define ADC_CR1_SCAN     (0x1U << 8)
#define ADC_CR1_AWDSGL   (0x1U << 9)
#define ADC_CR1_JAUTO    (0x1U << 10)
#define ADC_CR1_DISCEN   (0x1U << 11)
#define ADC_CR1_JDISCEN  (0x1U << 12)
#define ADC_CR1_DISCNUM  (0x7U << 13)
#define ADC_CR1_JAWDEN   (0x1U << 22)
#define ADC_CR1_AWDEN    (0x1U << 23)
#define ADC_CR1_RES      (0x3U << 24)
#define ADC_CR1_OVRIE    (0x1U << 26)

#define ADC_CR2_ADON     (0x1U << 0)
#define ADC_CR2_CONT     (0x1U << 1)
#define ADC_CR2_DMA      (0x1U << 8)
#define ADC_CR2_DDS      (0x1U << 9)
#define ADC_CR2_EOCS     (0x1U << 10)
#define ADC_CR2_ALIGN    (0x1U << 11)
#define ADC_CR2_JEXTSEL  (0xFU << 16)
#define ADC_CR2_JEXTEN   (0x3U << 20)
#define ADC_CR2_JSWSTART (0x1U << 22)
#define ADC_CR2_EXTSEL   (0xFU << 24)
#define ADC_CR2_EXTEN    (0x3U << 28)
#define ADC_CR2_SWSTART  (0x1U << 30)
#define ADC_CR2_JEXTEN_Msk ADC_CR2_JEXTEN

#define ADC_SMPR1_SMP10  (0x7U << 0)
#define ADC_SMPR1_SMP11  (0x7U << 3)
#define ADC_SMPR1_SMP12  (0x7U << 6)
#define ADC_SMPR1_SMP13  (0x7U << 9)
#define ADC_SMPR1_SMP14  (0x7U << 12)
#define ADC_SMPR1_SMP15  (0x7U << 15)
#define ADC_SMPR1_SMP16  (0x7U << 18)
#define ADC_SMPR1_SMP17  (0x7U << 21)
#define ADC_SMPR1_SMP18  (0x7U << 24)
#define ADC_SMPR2_SMP0   (0x7U << 0)
#define ADC_SMPR2_SMP1   (0x7U << 3)
#define ADC_SMPR2_SMP2   (0x7U << 6)
#define ADC_SMPR2_SMP3   (0x7U << 9)
#define ADC_SMPR2_SMP4   (0x7U << 12)
#define ADC_SMPR2_SMP5   (0x7U << 15)
#define ADC_SMPR2_SMP6   (0x7U << 18)
#define ADC_SMPR2_SMP7   (0x7U << 21)
#define ADC_SMPR2_SMP8   (0x7U << 24)
#define ADC_SMPR2_SMP9   (0x7U << 27)

#define ADC_JOFR1_JOFFSET1 (0xFFFU << 0)
#define ADC_JOFR2_JOFFSET2 (0xFFFU << 0)
#define ADC_JOFR3_JOFFSET3 (0xFFFU << 0)
#define ADC_JOFR4_JOFFSET4 (0xFFFU << 0)
#define ADC_HTR_HT       (0xFFFU << 0)
#define ADC_LTR_LT       (0xFFFU << 0)

#define ADC_SQR1_SQ13    (0x1FU << 0)
#define ADC_SQR1_SQ14    (0x1FU << 5)
#define ADC_SQR1_SQ15    (0x1FU << 10)
#define ADC_SQR1_SQ16    (0x1FU << 15)
#define ADC_SQR1_L       (0xFU << 20)
#define ADC_SQR2_SQ7     (0x1FU << 0)
#define ADC_SQR2_SQ8     (0x1FU << 5)
#define ADC_SQR2_SQ9     (0x1FU << 10)
#define ADC_SQR2_SQ10    (0x1FU << 15)
#define ADC_SQR2_SQ11    (0x1FU << 20)
#define ADC_SQR2_SQ12    (0x1FU << 25)
#define ADC_SQR3_SQ1     (0x1FU << 0)
#define ADC_SQR3_SQ2     (0x1FU << 5)
#define ADC_SQR3_SQ3     (0x1FU << 10)
#define ADC_SQR3_SQ4     (0x1FU << 15)
#define ADC_SQR3_SQ5     (0x1FU << 20)
#define ADC_SQR3_SQ6     (0x1FU << 25)
#define ADC_JSQR_JSQ1    (0x1FU << 0)
#define ADC_JSQR_JSQ2    (0x1FU << 5)
#define ADC_JSQR_JSQ3    (0x1FU << 10)
#define ADC_JSQR_JSQ4    (0x1FU << 15)
#define ADC_JSQR_JL      (0x3U << 20)

#define ADC_CCR_ADCPRE   (0x3U << 16)
#define ADC_CCR_TSVREFE  (0x1U << 23)


struct LL_ADC_InitTypeDef {
	uint32 Resolution = 0;
	uint32 DataAlignment = 0;
	uint32 SequencersScanMode = 0;
};


struct LL_ADC_CommonInitTypeDef {
	uint32 CommonClock = 0;
};


struct LL_ADC_REG_InitTypeDef {
	uint32 TriggerSource = 0;
	uint32 SequencerLength = 0;
	uint32 SequencerDiscont = 0;
	uint32 ContinuousMode = 0;
	uint32 DMATransfer = 0;
};


// LL constants. Their values are not used by the paths under test.
#define LL_ADC_CHANNEL_0                       0U
#define LL_ADC_CHANNEL_1                       1U
#define LL_ADC_CHANNEL_2                       2U
#define LL_ADC_CHANNEL_3                       3U
#define LL_ADC_CHANNEL_4                       4U
#define LL_ADC_CHANNEL_5                       5U
#define LL_ADC_CHANNEL_6                       6U
#define LL_ADC_CHANNEL_7                       7U
#define LL_ADC_CHANNEL_8                       8U
#define LL_ADC_CHANNEL_9                       9U
#define LL_ADC_CHANNEL_10                      0U
#define LL_ADC_CHANNEL_11                      0U
#define LL_ADC_CHANNEL_12                      0U
#define LL_ADC_CHANNEL_13                      0U
#define LL_ADC_CHANNEL_14                      0U
#define LL_ADC_CHANNEL_15                      0U
#define LL_ADC_CHANNEL_16                      0U
#define LL_ADC_CHANNEL_17                      0U
#define LL_ADC_CHANNEL_18                      0U
#define LL_ADC_CLOCK_SYNC_PCLK_DIV2            0U
#define LL_ADC_CLOCK_SYNC_PCLK_DIV4            (1U << 16)
#define LL_ADC_DATA_ALIGN_LEFT                 0U
#define LL_ADC_DATA_ALIGN_RIGHT                0U
#define LL_ADC_INJ_TRIG_INDEPENDENT            0U
#define LL_ADC_INJ_TRIG_SOFTWARE               0U
#define LL_ADC_INJ_TRIG_EXT_RISING             (1U << 20)
#define LL_ADC_INJ_TRIG_EXT_FALLING            (2U << 20)
#define LL_ADC_INJ_SEQ_SCAN_DISABLE            0U
#define LL_ADC_INJ_SEQ_SCAN_ENABLE_2RANKS      (1U << 20)
#define LL_ADC_INJ_SEQ_SCAN_ENABLE_3RANKS      (2U << 20)
#define LL_ADC_INJ_SEQ_SCAN_ENABLE_4RANKS      (3U << 20)
#define LL_ADC_INJ_RANK_1                      0U
#define LL_ADC_INJ_RANK_2                      1U
#define LL_ADC_INJ_RANK_3                      2U
#define LL_ADC_INJ_RANK_4                      3U
#define LL_ADC_REG_CONV_CONTINUOUS             0U
#define LL_ADC_REG_CONV_SINGLE                 0U
#define LL_ADC_REG_DMA_TRANSFER_NONE           0U
#define LL_ADC_REG_FLAG_EOC_UNITARY_CONV       0U
#define LL_ADC_REG_RANK_1                      0U
#define LL_ADC_REG_RANK_2                      0U
#define LL_ADC_REG_RANK_3                      0U
#define LL_ADC_REG_RANK_4                      0U
#define LL_ADC_REG_RANK_5                      0U
#define LL_ADC_REG_RANK_6                      0U
#define LL_ADC_REG_RANK_7                      0U
#define LL_ADC_REG_RANK_8                      0U
#define LL_ADC_REG_RANK_9                      0U
#define LL_ADC_REG_RANK_10                     0U
#define LL_ADC_REG_RANK_11                     0U
#define LL_ADC_REG_RANK_12                     0U
#define LL_ADC_REG_RANK_13                     0U
#define LL_ADC_REG_RANK_14                     0U
#define LL_ADC_REG_RANK_15                     0U
#define LL_ADC_REG_RANK_16                     0U
#define LL_ADC_REG_SEQ_DISCONT_DISABLE         0U
#define LL_ADC_REG_SEQ_SCAN_DISABLE            0U
#define LL_ADC_REG_SEQ_SCAN_ENABLE_2RANKS      0U
#define LL_ADC_REG_SEQ_SCAN_ENABLE_3RANKS      0U
#define LL_ADC_REG_SEQ_SCAN_ENABLE_4RANKS      0U
#define LL_ADC_REG_SEQ_SCAN_ENABLE_5RANKS      0U
#define LL_ADC_REG_SEQ_SCAN_ENABLE_6RANKS      0U
#define LL_ADC_REG_SEQ_SCAN_ENABLE_7RANKS      0U
#define LL_ADC_REG_SEQ_SCAN_ENABLE_8RANKS      0U
#define LL_ADC_REG_SEQ_SCAN_ENABLE_9RANKS      0U
#define LL_ADC_REG_SEQ_SCAN_ENABLE_10RANKS     0U
#define LL_ADC_REG_SEQ_SCAN_ENABLE_11RANKS     0U
#define LL_ADC_REG_SEQ_SCAN_ENABLE_12RANKS     0U
#define LL_ADC_REG_SEQ_SCAN_ENABLE_13RANKS     0U
#define LL_ADC_REG_SEQ_SCAN_ENABLE_14RANKS     0U
#define LL_ADC_REG_SEQ_SCAN_ENABLE_15RANKS     0U
#define LL_ADC_REG_SEQ_SCAN_ENABLE_16RANKS     0U
// The regular trigger codes, copied from the ST LL header Drivers/HAL/Inc/stm32f4xx_ll_adc.h. The software source is 0 (line 655).
// Each external source is its EXTSEL code with the rising edge EXTEN_0, which is ADC_REG_TRIG_EXT_EDGE_DEFAULT (line 110). The
// external constants are the header's own expressions, lines 656 to 671, and the edges are lines 679 and 680.
#define ADC_CR2_EXTSEL_0 (0x1U << 24)  // device header stm32f401xe.h line 950
#define ADC_CR2_EXTSEL_1 (0x2U << 24)
#define ADC_CR2_EXTSEL_2 (0x4U << 24)
#define ADC_CR2_EXTSEL_3 (0x8U << 24)
#define ADC_CR2_EXTEN_0  (0x1U << 28)  // device header stm32f401xe.h line 957
#define ADC_CR2_EXTEN_1  (0x2U << 28)
#define ADC_REG_TRIG_EXT_EDGE_DEFAULT (ADC_CR2_EXTEN_0)  // header line 110

#define LL_ADC_REG_TRIG_SOFTWARE               0x00000000U  // header line 655
#define LL_ADC_REG_TRIG_EXT_TIM1_CH1           (ADC_REG_TRIG_EXT_EDGE_DEFAULT)  // header line 656
#define LL_ADC_REG_TRIG_EXT_TIM1_CH2           (ADC_CR2_EXTSEL_0 | ADC_REG_TRIG_EXT_EDGE_DEFAULT)  // line 657
#define LL_ADC_REG_TRIG_EXT_TIM1_CH3           (ADC_CR2_EXTSEL_1 | ADC_REG_TRIG_EXT_EDGE_DEFAULT)  // line 658
#define LL_ADC_REG_TRIG_EXT_TIM2_CH2           (ADC_CR2_EXTSEL_1 | ADC_CR2_EXTSEL_0 | ADC_REG_TRIG_EXT_EDGE_DEFAULT)  // line 659
#define LL_ADC_REG_TRIG_EXT_TIM2_CH3           (ADC_CR2_EXTSEL_2 | ADC_REG_TRIG_EXT_EDGE_DEFAULT)  // line 660
#define LL_ADC_REG_TRIG_EXT_TIM2_CH4           (ADC_CR2_EXTSEL_2 | ADC_CR2_EXTSEL_0 | ADC_REG_TRIG_EXT_EDGE_DEFAULT)  // line 661
#define LL_ADC_REG_TRIG_EXT_TIM2_TRGO          (ADC_CR2_EXTSEL_2 | ADC_CR2_EXTSEL_1 | ADC_REG_TRIG_EXT_EDGE_DEFAULT)  // line 662
#define LL_ADC_REG_TRIG_EXT_TIM3_CH1           (ADC_CR2_EXTSEL_2 | ADC_CR2_EXTSEL_1 | ADC_CR2_EXTSEL_0 | ADC_REG_TRIG_EXT_EDGE_DEFAULT)  // line 663
#define LL_ADC_REG_TRIG_EXT_TIM3_TRGO          (ADC_CR2_EXTSEL_3 | ADC_REG_TRIG_EXT_EDGE_DEFAULT)  // line 664
#define LL_ADC_REG_TRIG_EXT_TIM4_CH4           (ADC_CR2_EXTSEL_3 | ADC_CR2_EXTSEL_0 | ADC_REG_TRIG_EXT_EDGE_DEFAULT)  // line 665
#define LL_ADC_REG_TRIG_EXT_TIM5_CH1           (ADC_CR2_EXTSEL_3 | ADC_CR2_EXTSEL_1 | ADC_REG_TRIG_EXT_EDGE_DEFAULT)  // line 666
#define LL_ADC_REG_TRIG_EXT_TIM5_CH2           (ADC_CR2_EXTSEL_3 | ADC_CR2_EXTSEL_1 | ADC_CR2_EXTSEL_0 | ADC_REG_TRIG_EXT_EDGE_DEFAULT)  // line 667
#define LL_ADC_REG_TRIG_EXT_TIM5_CH3           (ADC_CR2_EXTSEL_3 | ADC_CR2_EXTSEL_2 | ADC_REG_TRIG_EXT_EDGE_DEFAULT)  // line 668
#define LL_ADC_REG_TRIG_EXT_TIM8_CH1           (ADC_CR2_EXTSEL_3 | ADC_CR2_EXTSEL_2 | ADC_CR2_EXTSEL_0 | ADC_REG_TRIG_EXT_EDGE_DEFAULT)  // line 669
#define LL_ADC_REG_TRIG_EXT_TIM8_TRGO          (ADC_CR2_EXTSEL_3 | ADC_CR2_EXTSEL_2 | ADC_CR2_EXTSEL_1 | ADC_REG_TRIG_EXT_EDGE_DEFAULT)  // line 670
#define LL_ADC_REG_TRIG_EXT_EXTI_LINE11        (ADC_CR2_EXTSEL_3 | ADC_CR2_EXTSEL_2 | ADC_CR2_EXTSEL_1 | ADC_CR2_EXTSEL_0 | ADC_REG_TRIG_EXT_EDGE_DEFAULT)  // line 671
#define LL_ADC_REG_TRIG_EXT_RISING             (ADC_CR2_EXTEN_0)  // line 679
#define LL_ADC_REG_TRIG_EXT_FALLING            (ADC_CR2_EXTEN_1)  // line 680
#define LL_ADC_RESOLUTION_6B                   0U
#define LL_ADC_RESOLUTION_8B                   0U
#define LL_ADC_RESOLUTION_10B                  0U
#define LL_ADC_RESOLUTION_12B                  0U
#define LL_ADC_SAMPLINGTIME_3CYCLES            0U
#define LL_ADC_SAMPLINGTIME_15CYCLES           0U
#define LL_ADC_SAMPLINGTIME_28CYCLES           0U
#define LL_ADC_SAMPLINGTIME_56CYCLES           0U
#define LL_ADC_SAMPLINGTIME_84CYCLES           0U
#define LL_ADC_SAMPLINGTIME_112CYCLES          0U
#define LL_ADC_SAMPLINGTIME_144CYCLES          0U
#define LL_ADC_SAMPLINGTIME_480CYCLES          0U
#define LL_ADC_SEQ_SCAN_DISABLE                0U
#define LL_ADC_SEQ_SCAN_ENABLE                 0U


inline ErrorStatus LL_ADC_Init(ADC_TypeDef *, LL_ADC_InitTypeDef *) { return SUCCESS; }
// The two calls read and write the prescaler bits of CCR and nothing else of the common registers.
inline uint32_t LL_ADC_GetCommonClock(ADC_Common_TypeDef *common) { return common->CCR & ADC_CCR_ADCPRE; }
inline void LL_ADC_SetCommonClock(ADC_Common_TypeDef *common, uint32_t clock) { common->CCR = (common->CCR & ~ADC_CCR_ADCPRE) | clock; }
// The real LL_ADC_REG_Init (stm32f4xx_ll_adc.c lines 680 to 761, CR2 MODIFY_REG at line 734) uses EXTSEL and EXTEN in the mask and writes the source's
// EXTSEL bits, so EXTEN is cleared and the regular trigger is left off until an external start arms it.
inline ErrorStatus LL_ADC_REG_Init(ADC_TypeDef *adc, LL_ADC_REG_InitTypeDef *init) {
	adc->CR2 = (adc->CR2 & ~(ADC_CR2_EXTSEL | ADC_CR2_EXTEN)) | (init->TriggerSource & ADC_CR2_EXTSEL);
	return SUCCESS;
}

inline uint32 LL_ADC_IsEnabled(ADC_TypeDef *adc) { return (adc->CR2 & ADC_CR2_ADON) != 0; }
inline void LL_ADC_Enable(ADC_TypeDef *adc) { adc->CR2 |= ADC_CR2_ADON; }

inline void LL_ADC_REG_SetFlagEndOfConversion(ADC_TypeDef *, uint32) { }
inline void LL_ADC_Disable(ADC_TypeDef *adc) { adc->CR2 &= ~ADC_CR2_ADON; }
// The real setter (stm32f4xx_ll_adc.h line 2156) MODIFY_REGs EXTSEL only and leaves EXTEN as it is.
inline void LL_ADC_REG_SetTriggerSource(ADC_TypeDef *adc, uint32 source) {
	adc->CR2 = (adc->CR2 & ~ADC_CR2_EXTSEL) | (source & ADC_CR2_EXTSEL);
}
inline void LL_ADC_REG_SetSequencerRanks(ADC_TypeDef *, uint32, uint32) { }
inline void LL_ADC_SetChannelSamplingTime(ADC_TypeDef *, uint32, uint32) { }

// A software start ends the conversion at once unless a test turns this off, which leaves the end-of-conversion flag down.
inline bool simConversionCompletes = true;

// The number of software starts (SWSTART writes) the port has made, so a test can tell a software read from an external one.
inline uint32 simSoftwareStarts = 0;

inline void LL_ADC_REG_StartConversionSWStart(ADC_TypeDef *adc) {
	simSoftwareStarts++;
	if (simConversionCompletes) {
		adc->SR |= ADC_SR_EOC;
	}
}
// The real query (stm32f4xx_ll_adc.h line 2222) is EXTEN == 0. A software start and an armed external trigger therefore differ by EXTEN,
// not by EXTSEL, so the adapter must decide software versus external from its own configured source.
inline uint32 LL_ADC_REG_IsTriggerSourceSWStart(const ADC_TypeDef *adc) {
	return (adc->CR2 & ADC_CR2_EXTEN) == (LL_ADC_REG_TRIG_SOFTWARE & ADC_CR2_EXTEN) ? 1U : 0U;
}
inline uint32 LL_ADC_REG_GetFlagEndOfConversion(ADC_TypeDef *) { return 0; }
inline uint16 LL_ADC_REG_ReadConversionData12(ADC_TypeDef *adc) { return static_cast<uint16>(adc->DR); }

// A trigger event on the regular group (RM0383 11.6): with the ADC on and the trigger enabled (EXTEN nonzero, RM0383 bits 29:28), the
// event converts once, which sets the end-of-conversion flag and leaves the result in DR. Without the enable the event changes nothing
// and returns false, as the part ignores the event.
inline bool SimRegularTriggerEvent(ADC_TypeDef *adc, uint16 value) {
	if ((adc->CR2 & ADC_CR2_ADON) == 0U || (adc->CR2 & ADC_CR2_EXTEN) == 0U) {
		return false;
	}

	adc->SR |= ADC_SR_EOC;
	adc->DR = value & 0xFFFU;
	return true;
}


// A scripted external event for a blocking read, which waits in the flag reads and cannot be called by the test. The event fires on
// the simExternalEventAfterFlagReads-th end-of-conversion flag read of the instance, and 0 disables it.
inline uint32 simExternalEventAfterFlagReads = 0;
inline uint16 simExternalEventValue = 0;

// The address the DMA reads for the regular data: the DR register of the instance, as the register takes it (the low 32 bits).
#define LL_ADC_DMA_REG_REGULAR_DATA            0U
inline uint32 LL_ADC_DMA_GetRegAddr(ADC_TypeDef *adc, uint32) { return static_cast<uint32>(reinterpret_cast<uintptr_t>(&adc->DR)); }

inline uint32 LL_ADC_INJ_IsTriggerSourceSWStart(ADC_TypeDef *) { return 0; }

// The injected group. The sequence length sits in JSQR JL, a channel in the JSQ field of its rank (5 bits each, JSQ1 at bit 0),
// the trigger source in CR2 JEXTSEL, and the trigger edge in CR2 JEXTEN. A software start ends the group at once unless a
// test turns the conversion off.
inline void LL_ADC_INJ_SetSequencerLength(ADC_TypeDef *adc, uint32 length) {
	adc->JSQR = (adc->JSQR & ~ADC_JSQR_JL) | length;
}

inline void LL_ADC_INJ_SetSequencerRanks(ADC_TypeDef *adc, uint32 rank, uint32 channel) {
	uint32 shift = 5U * rank;
	adc->JSQR = (adc->JSQR & ~(0x1FU << shift)) | ((channel & 0x1FU) << shift);
}

inline void LL_ADC_INJ_SetTriggerSource(ADC_TypeDef *adc, uint32 source) {
	adc->CR2 = (adc->CR2 & ~ADC_CR2_JEXTSEL) | ((source & 0xFU) << 16);
}

inline void LL_ADC_INJ_StartConversionExtTrig(ADC_TypeDef *adc, uint32 edge) {
	adc->CR2 |= edge;
}

inline void LL_ADC_INJ_StartConversionSWStart(ADC_TypeDef *adc) {
	adc->CR2 |= ADC_CR2_JSWSTART;
	if (simConversionCompletes) {
		adc->SR |= ADC_SR_JEOC;
	}
}

inline uint16 LL_ADC_INJ_ReadConversionData12(ADC_TypeDef *adc, uint32 rank) { return static_cast<uint16>(adc->JDR[rank]); }
inline uint32 LL_ADC_INJ_GetSequencerLength(ADC_TypeDef *) { return 0; }
inline uint32 LL_ADC_INJ_GetTrigAuto(ADC_TypeDef *) { return 0; }

inline uint32 LL_ADC_IsActiveFlag_AWD1(ADC_TypeDef *adc) { return (adc->SR & ADC_SR_AWD) != 0; }
inline uint32 LL_ADC_IsActiveFlag_EOCS(ADC_TypeDef *adc) {
	SimStepTick();
	if (simExternalEventAfterFlagReads != 0U && --simExternalEventAfterFlagReads == 0U) {
		SimRegularTriggerEvent(adc, simExternalEventValue);
	}
	return (adc->SR & ADC_SR_EOC) != 0;
}
inline uint32 LL_ADC_IsActiveFlag_JEOS(ADC_TypeDef *adc) {
	SimStepTick();
	return (adc->SR & ADC_SR_JEOC) != 0;
}
inline uint32 LL_ADC_IsActiveFlag_OVR(ADC_TypeDef *adc) { return (adc->SR & ADC_SR_OVR) != 0; }

inline uint32 LL_ADC_IsEnabledIT_AWD1(ADC_TypeDef *adc) { return (adc->CR1 & ADC_CR1_AWDIE) != 0; }
inline uint32 LL_ADC_IsEnabledIT_EOCS(ADC_TypeDef *adc) { return (adc->CR1 & ADC_CR1_EOCIE) != 0; }
inline uint32 LL_ADC_IsEnabledIT_JEOS(ADC_TypeDef *adc) { return (adc->CR1 & ADC_CR1_JEOCIE) != 0; }
inline uint32 LL_ADC_IsEnabledIT_OVR(ADC_TypeDef *adc) { return (adc->CR1 & ADC_CR1_OVRIE) != 0; }

inline void LL_ADC_ClearFlag_AWD1(ADC_TypeDef *adc) { adc->SR &= ~ADC_SR_AWD; }
inline void LL_ADC_ClearFlag_EOCS(ADC_TypeDef *adc) { adc->SR &= ~ADC_SR_EOC; }
inline void LL_ADC_ClearFlag_JEOS(ADC_TypeDef *adc) { adc->SR &= ~ADC_SR_JEOC; }
inline void LL_ADC_EnableIT_JEOS(ADC_TypeDef *adc) { adc->CR1 |= ADC_CR1_JEOCIE; }
inline void LL_ADC_ClearFlag_OVR(ADC_TypeDef *adc) { adc->SR &= ~ADC_SR_OVR; }

inline void LL_ADC_EnableIT_EOCS(ADC_TypeDef *adc) { adc->CR1 |= ADC_CR1_EOCIE; }
inline void LL_ADC_EnableIT_OVR(ADC_TypeDef *adc) { adc->CR1 |= ADC_CR1_OVRIE; }
inline void LL_ADC_DisableIT_EOCS(ADC_TypeDef *adc) { adc->CR1 &= ~ADC_CR1_EOCIE; }
inline void LL_ADC_DisableIT_JEOS(ADC_TypeDef *adc) { adc->CR1 &= ~ADC_CR1_JEOCIE; }
inline void LL_ADC_EnableIT_AWD1(ADC_TypeDef *adc) { adc->CR1 |= ADC_CR1_AWDIE; }
inline void LL_ADC_DisableIT_AWD1(ADC_TypeDef *adc) { adc->CR1 &= ~ADC_CR1_AWDIE; }
inline void LL_ADC_DisableIT_OVR(ADC_TypeDef *adc) { adc->CR1 &= ~ADC_CR1_OVRIE; }
