#pragma once
// Register model of the STM32F1 DAC for the host tests, high-density and connectivity-line parts (RM0008 section 12). It has the
// LL functions and constants that DACAdapterF1.h reaches, and nothing else. The names are the F1 ones (stm32f1xx_ll_dac.h and the
// CMSIS header of the part). The model keeps CR with the CMSIS bit positions, so a test reads the enable, trigger, DMA request
// and buffer bits that the adapter wrote, and the TSELx code that LL_DAC_Init wrote for the channel. The F1 DAC has no status
// register and no underrun flag, so the model has none either.
#include <System/System.h>


// CR bits, channel 1 then channel 2 (CMSIS names; channel 2 bits sit 16 bits higher).
#define DAC_CR_EN1           (1U << 0)
#define DAC_CR_BOFF1         (1U << 1)
#define DAC_CR_TEN1          (1U << 2)
#define DAC_CR_TSEL1_0       (1U << 3)
#define DAC_CR_TSEL1_1       (1U << 4)
#define DAC_CR_TSEL1_2       (1U << 5)
#define DAC_CR_DMAEN1        (1U << 12)
#define DAC_CR_EN2           (1U << 16)
#define DAC_CR_BOFF2         (1U << 17)
#define DAC_CR_TEN2          (1U << 18)
#define DAC_CR_DMAEN2        (1U << 28)

#define DAC_CR_TSEL1         (DAC_CR_TSEL1_0 | DAC_CR_TSEL1_1 | DAC_CR_TSEL1_2)
#define DAC_CR_WAVE1         (3U << 6)


struct DAC_TypeDef {
	uint32 CR = 0;
	uint32 SWTRIGR = 0;
};


struct LL_DAC_InitTypeDef {
	uint32 TriggerSource = 0;
	uint32 WaveAutoGeneration = 0;
	uint32 WaveAutoGenerationConfig = 0;
	uint32 OutputBuffer = 0;
};


typedef enum {
	SUCCESS = 0,
	ERROR = 1
} ErrorStatus;


// LL constants. The trigger codes are the TSEL1 field of CR, as the F1 header has them for channel 1 (RM0008 Table 74).
#define LL_DAC_CHANNEL_1                          1U
#define LL_DAC_CHANNEL_2                          2U
#define LL_DAC_DELAY_STARTUP_VOLTAGE_SETTLING_US  15UL
#define LL_DAC_DMA_REG_DATA_12BITS_RIGHT_ALIGNED  0x00000000U
#define LL_DAC_NOISE_LFSR_UNMASK_BIT0             0x00000000UL
#define LL_DAC_OUTPUT_BUFFER_ENABLE               0x00000000UL
#define LL_DAC_OUTPUT_BUFFER_DISABLE              (DAC_CR_BOFF1)
#define LL_DAC_WAVE_AUTO_GENERATION_NONE          0x00000000UL
#define LL_DAC_TRIG_EXT_TIM6_TRGO                 0x00000000UL
#define LL_DAC_TRIG_EXT_TIM3_TRGO                 (DAC_CR_TSEL1_0)
#define LL_DAC_TRIG_EXT_TIM7_TRGO                 (DAC_CR_TSEL1_1)
#define LL_DAC_TRIG_EXT_TIM5_TRGO                 (DAC_CR_TSEL1_1 | DAC_CR_TSEL1_0)
#define LL_DAC_TRIG_EXT_TIM2_TRGO                 (DAC_CR_TSEL1_2)
#define LL_DAC_TRIG_EXT_TIM4_TRGO                 (DAC_CR_TSEL1_2 | DAC_CR_TSEL1_0)
#define LL_DAC_TRIG_EXT_EXTI_LINE9                (DAC_CR_TSEL1_2 | DAC_CR_TSEL1_1)
#define LL_DAC_TRIG_SOFTWARE                      (DAC_CR_TSEL1_2 | DAC_CR_TSEL1_1 | DAC_CR_TSEL1_0)


// The DAC base of the part, for the holding register addresses: DHR12R1 at 0x08 and DHR12R2 at 0x14 (RM0008 Table 75).
#define SIM_DAC_BASE                              0x40007400U


// Model state. The test resets it before each case.
inline uint32 simDacInitCount = 0;
inline uint32 simDacEnableCount = 0;
inline uint32 simDacLastTrigger = 0;
inline uint32 simDacLastData = 0;


inline void SimDacResetModel() {
	simDacInitCount = 0;
	simDacEnableCount = 0;
	simDacLastTrigger = 0;
	simDacLastData = 0;
}


// The shift of a channel's bits in CR: channel 1 uses the low half, channel 2 the bits 16 higher.
inline uint32 SimDacShift(uint32 channel) {
	return channel == LL_DAC_CHANNEL_2 ? 16U : 0U;
}


// LL_DAC_Init writes the trigger, the buffer and the wave-off code of the channel, and only while the channel is disabled.
inline ErrorStatus LL_DAC_Init(DAC_TypeDef *dac, uint32 channel, const LL_DAC_InitTypeDef *init) {
	uint32 shift = SimDacShift(channel);
	if ((dac->CR & (DAC_CR_EN1 << shift)) != 0) {
		return ERROR;
	}

	simDacInitCount++;
	simDacLastTrigger = init->TriggerSource;
	uint32 mask = (DAC_CR_TSEL1 | DAC_CR_WAVE1 | DAC_CR_BOFF1) << shift;
	uint32 value = (init->TriggerSource | init->WaveAutoGeneration | init->OutputBuffer) << shift;
	dac->CR = (dac->CR & ~mask) | (value & mask);
	return SUCCESS;
}


inline void LL_DAC_Enable(DAC_TypeDef *dac, uint32 channel) {
	simDacEnableCount++;
	dac->CR |= (DAC_CR_EN1 << SimDacShift(channel));
}


inline void LL_DAC_Disable(DAC_TypeDef *dac, uint32 channel) {
	dac->CR &= ~(DAC_CR_EN1 << SimDacShift(channel));
}


inline uint32 LL_DAC_IsEnabled(const DAC_TypeDef *dac, uint32 channel) {
	return (dac->CR & (DAC_CR_EN1 << SimDacShift(channel))) != 0 ? 1U : 0U;
}


inline void LL_DAC_EnableDMAReq(DAC_TypeDef *dac, uint32 channel) {
	dac->CR |= (DAC_CR_DMAEN1 << SimDacShift(channel));
}


inline void LL_DAC_DisableDMAReq(DAC_TypeDef *dac, uint32 channel) {
	dac->CR &= ~(DAC_CR_DMAEN1 << SimDacShift(channel));
}


inline void LL_DAC_EnableTrigger(DAC_TypeDef *dac, uint32 channel) {
	dac->CR |= (DAC_CR_TEN1 << SimDacShift(channel));
}


inline void LL_DAC_DisableTrigger(DAC_TypeDef *dac, uint32 channel) {
	dac->CR &= ~(DAC_CR_TEN1 << SimDacShift(channel));
}


inline void LL_DAC_ConvertData12RightAligned(DAC_TypeDef *, uint32, uint32 data) {
	simDacLastData = data;
}


inline uint32 LL_DAC_DMA_GetRegAddr(const DAC_TypeDef *, uint32 channel, uint32) {
	return SIM_DAC_BASE + (channel == LL_DAC_CHANNEL_2 ? 0x14U : 0x08U);
}
