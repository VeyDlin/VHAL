#pragma once
// Register model of the G0 DAC for the host tests (RM0444, the DAC section). It has the CMSIS bit names of the registers that
// DACAdapterG0.h reaches, and the LL functions with their vendor signatures, and nothing else. Channel 1 keeps its control bits
// in the low half of CR and channel 2 in the high half, as the device does. LL_DAC_DeInit records the call and resets the whole
// DAC, as the vendor does, so a test can see that a channel deinitialization never makes it.
#include <System/System.h>
#include <SimTick.h>
#include <Stm32G0DmaSim.h>
#include <cstdint>
#include <vector>


// CR bits, channel 1 and channel 2.
#define DAC_CR_EN1          (1U << 0)
#define DAC_CR_TEN1         (1U << 2)
#define DAC_CR_TSEL1_0      (1U << 3)
#define DAC_CR_TSEL1_1      (1U << 4)
#define DAC_CR_TSEL1_2      (1U << 5)
#define DAC_CR_TSEL1_3      (1U << 6)
#define DAC_CR_DMAEN1       (1U << 12)
#define DAC_CR_DMAUDRIE1    (1U << 13)
#define DAC_CR_EN2          (1U << 16)
#define DAC_CR_TEN2         (1U << 18)
#define DAC_CR_DMAEN2       (1U << 28)
#define DAC_CR_DMAUDRIE2    (1U << 29)

// SR bits: the DMA underrun flags.
#define DAC_SR_DMAUDR1      (1U << 13)
#define DAC_SR_DMAUDR2      (1U << 29)

// MCR bit of the output buffer disable.
#define DAC_MCR_MODE1_1     (1U << 1)


// LL constants. The channel values are the model's own encoding.
#define LL_DAC_CHANNEL_1                            0x00000001U
#define LL_DAC_CHANNEL_2                            0x00000002U
#define LL_DAC_TRIG_SOFTWARE                        0x00000000U
#define LL_DAC_TRIG_EXT_TIM1_TRGO                   DAC_CR_TSEL1_0
#define LL_DAC_TRIG_EXT_TIM3_TRGO                   (DAC_CR_TSEL1_1 | DAC_CR_TSEL1_0)
#define LL_DAC_TRIG_EXT_EXTI_LINE9                  (DAC_CR_TSEL1_3 | DAC_CR_TSEL1_2 | DAC_CR_TSEL1_0)
#define LL_DAC_WAVE_AUTO_GENERATION_NONE            0x00000000U
#define LL_DAC_NOISE_LFSR_UNMASK_BIT0               0x00000000U
#define LL_DAC_OUTPUT_BUFFER_ENABLE                 0x00000000U
#define LL_DAC_OUTPUT_BUFFER_DISABLE                DAC_MCR_MODE1_1
#define LL_DAC_OUTPUT_CONNECT_GPIO                  0x00000000U
#define LL_DAC_OUTPUT_MODE_NORMAL                   0x00000000U
#define LL_DAC_DMA_REG_DATA_12BITS_RIGHT_ALIGNED    0x00000000U
#define LL_DAC_DELAY_STARTUP_VOLTAGE_SETTLING_US    8U


struct DAC_TypeDef {
	uint32 CR = 0;
	uint32 SR = 0;
	uint32 DHR12R1 = 0;
	uint32 DHR12R2 = 0;
};


struct LL_DAC_InitTypeDef {
	uint32 TriggerSource;
	uint32 WaveAutoGeneration;
	uint32 WaveAutoGenerationConfig;
	uint32 OutputBuffer;
	uint32 OutputConnection;
	uint32 OutputMode;
};


inline DAC_TypeDef simDac1;
#define DAC1 (&simDac1)


// Each reset LL_DAC_DeInit ran, in call order. A channel deinitialization must leave this empty.
inline std::vector<const DAC_TypeDef *> simDacDeInitCalls;


inline DAC_TypeDef *SimMutable(const DAC_TypeDef *dac) {
	return const_cast<DAC_TypeDef *>(dac);
}


inline uint32 ChannelShift(uint32 channel) {
	return channel == LL_DAC_CHANNEL_2 ? 16U : 0U;
}


// The whole DAC is reset, both channels with it, as the vendor does.
inline ErrorStatus LL_DAC_DeInit(const DAC_TypeDef *dac) {
	simDacDeInitCalls.push_back(dac);

	*SimMutable(dac) = DAC_TypeDef();
	return SUCCESS;
}


inline ErrorStatus LL_DAC_Init(DAC_TypeDef *dac, uint32 channel, const LL_DAC_InitTypeDef *init) {
	uint32 shift = ChannelShift(channel);
	uint32 trigger = init->TriggerSource & (DAC_CR_TSEL1_0 | DAC_CR_TSEL1_1 | DAC_CR_TSEL1_2 | DAC_CR_TSEL1_3);

	dac->CR &= ~((0xFU << (shift + 3)) | (1U << (shift + 2)));
	dac->CR |= (trigger << shift) | ((init->TriggerSource != LL_DAC_TRIG_SOFTWARE) ? (1U << (shift + 2)) : 0U);
	return SUCCESS;
}


inline void LL_DAC_Enable(DAC_TypeDef *dac, uint32 channel) { dac->CR |= 1U << ChannelShift(channel); }
inline void LL_DAC_Disable(DAC_TypeDef *dac, uint32 channel) { dac->CR &= ~(1U << ChannelShift(channel)); }
inline uint32 LL_DAC_IsEnabled(const DAC_TypeDef *dac, uint32 channel) { return (dac->CR & (1U << ChannelShift(channel))) != 0 ? 1U : 0U; }


inline void LL_DAC_EnableTrigger(DAC_TypeDef *dac, uint32 channel) { dac->CR |= 1U << (ChannelShift(channel) + 2); }
inline void LL_DAC_DisableTrigger(DAC_TypeDef *dac, uint32 channel) { dac->CR &= ~(1U << (ChannelShift(channel) + 2)); }
inline void LL_DAC_EnableDMAReq(DAC_TypeDef *dac, uint32 channel) { dac->CR |= 1U << (channel == LL_DAC_CHANNEL_2 ? 28U : 12U); }
inline void LL_DAC_DisableDMAReq(DAC_TypeDef *dac, uint32 channel) { dac->CR &= ~(1U << (channel == LL_DAC_CHANNEL_2 ? 28U : 12U)); }


// The data holding register has no address in the model: the tests do not run a DMA transfer.
inline uint32 LL_DAC_DMA_GetRegAddr(const DAC_TypeDef *, uint32, uint32) { return 0U; }


inline void LL_DAC_ConvertData12RightAligned(DAC_TypeDef *dac, uint32 channel, uint32 data) {
	if (channel == LL_DAC_CHANNEL_2) {
		dac->DHR12R2 = data;
		return;
	}
	dac->DHR12R1 = data;
}


inline uint32 LL_DAC_IsActiveFlag_DMAUDR1(const DAC_TypeDef *dac) { return (dac->SR & DAC_SR_DMAUDR1) != 0 ? 1U : 0U; }
inline uint32 LL_DAC_IsActiveFlag_DMAUDR2(const DAC_TypeDef *dac) { return (dac->SR & DAC_SR_DMAUDR2) != 0 ? 1U : 0U; }
inline void LL_DAC_ClearFlag_DMAUDR1(DAC_TypeDef *dac) { dac->SR &= ~DAC_SR_DMAUDR1; }
inline void LL_DAC_ClearFlag_DMAUDR2(DAC_TypeDef *dac) { dac->SR &= ~DAC_SR_DMAUDR2; }

inline void LL_DAC_EnableIT_DMAUDR1(DAC_TypeDef *dac) { dac->CR |= DAC_CR_DMAUDRIE1; }
inline void LL_DAC_EnableIT_DMAUDR2(DAC_TypeDef *dac) { dac->CR |= DAC_CR_DMAUDRIE2; }
inline void LL_DAC_DisableIT_DMAUDR1(DAC_TypeDef *dac) { dac->CR &= ~DAC_CR_DMAUDRIE1; }
inline void LL_DAC_DisableIT_DMAUDR2(DAC_TypeDef *dac) { dac->CR &= ~DAC_CR_DMAUDRIE2; }
inline uint32 LL_DAC_IsEnabledIT_DMAUDR1(const DAC_TypeDef *dac) { return (dac->CR & DAC_CR_DMAUDRIE1) != 0 ? 1U : 0U; }
inline uint32 LL_DAC_IsEnabledIT_DMAUDR2(const DAC_TypeDef *dac) { return (dac->CR & DAC_CR_DMAUDRIE2) != 0 ? 1U : 0U; }
