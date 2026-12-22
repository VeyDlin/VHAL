#pragma once
// Register model of the G4 DAC for the host tests. It has the LL functions and constants that DacAdapterG4.h reaches, and
// nothing else. The register fields the tests read or write hold the RM0440 bit positions: the channel enables, the triggers,
// the DMA requests, the DMA underrun interrupt enables and flags, and the data holding registers. The channel constants are the
// shim's own codes (1 and 2), not the composite values of the vendor header, because only the bits above are modelled.
// LL_DAC_DeInit() is declared with the vendor signature and records each call, so a test can see that the adapter never resets
// the whole DAC. The clock comes from the shared F4 host shim, which the test build puts on its include path.
#include <System/System.h>
#include <SimTick.h>
#include <Stm32G4DmaSim.h>
#include <cstddef>
#include <cstdint>
#include <vector>


// The device the shim models. On it DAC2 has one channel (Drivers/HAL/Inc/stm32g4xx_hal_dac.h lines 506 to 511), which the pair refuses.
#define STM32G474xx


// One store to the control register: the value before it and the value after it.
struct DacControlWrite {
	uint32 before = 0;
	uint32 after = 0;
};


// Every store to CR is recorded, so a test can see how many writes a call made and which bits each one changed.
inline std::vector<DacControlWrite> simDacControlWrites;


class DacControlRegister {
private:
	uint32 stored = 0;


public:
	DacControlRegister &operator=(uint32 value) {
		Store(value);
		return *this;
	}


	DacControlRegister &operator|=(uint32 value) {
		Store(stored | value);
		return *this;
	}


	DacControlRegister &operator&=(uint32 value) {
		Store(stored & value);
		return *this;
	}


	operator uint32() const {
		return stored;
	}


private:
	void Store(uint32 value) {
		simDacControlWrites.push_back({ stored, value });
		stored = value;
	}
};


struct DAC_TypeDef {
	DacControlRegister CR;
	uint32 SWTRIGR = 0;
	uint32 DHR12R1 = 0;
	uint32 DHR12L1 = 0;
	uint32 DHR8R1 = 0;
	uint32 DHR12R2 = 0;
	uint32 DHR12L2 = 0;
	uint32 DHR8R2 = 0;
	uint32 DHR12RD = 0;
	uint32 DHR12LD = 0;
	uint32 DHR8RD = 0;
	uint32 DOR1 = 0;
	uint32 DOR2 = 0;
	uint32 SR = 0;
	uint32 CCR = 0;
	uint32 MCR = 0;
	uint32 SHSR1 = 0;
	uint32 SHSR2 = 0;
	uint32 SHHR = 0;
	uint32 SHRR = 0;
	uint32 STR1 = 0;
	uint32 STR2 = 0;
	uint32 STMODR = 0;
};


// The instances the port compares with in DmaRequestLine() and in the pair's channel check. The tests use their own DAC_TypeDef
// objects for the channels. DAC2 is the single-channel instance: the pair must refuse it.
inline DAC_TypeDef simDac1;
inline DAC_TypeDef simDac2;
#define DAC1 (&simDac1)
#define DAC2 (&simDac2)

#define DAC_CR_EN1                  (0x1U << 0)
#define DAC_CR_TEN1                 (0x1U << 1)
#define DAC_CR_TSEL1_0              (0x1U << 2)
#define DAC_CR_TSEL1_1              (0x2U << 2)
#define DAC_CR_TSEL1_2              (0x4U << 2)
#define DAC_CR_TSEL1_3              (0x8U << 2)
#define DAC_CR_TSEL1                (0xFU << 2)
#define DAC_CR_TSEL2                (0xFU << 18)
#define DAC_CR_DMAEN1               (0x1U << 12)
#define DAC_CR_DMAUDRIE1            (0x1U << 13)
#define DAC_CR_EN2                  (0x1U << 16)
#define DAC_CR_TEN2                 (0x1U << 17)
#define DAC_CR_DMAEN2               (0x1U << 28)
#define DAC_CR_DMAUDRIE2            (0x1U << 29)
#define DAC_SR_DMAUDR1              (0x1U << 13)
#define DAC_SR_DMAUDR2              (0x1U << 29)
#define DAC_MCR_MODE1_0             (0x1U << 0)
#define DAC_MCR_MODE1_1             (0x2U << 0)
#define DAC_MCR_MODE1_2             (0x4U << 0)

#define LL_DAC_CHANNEL_1 1U
#define LL_DAC_CHANNEL_2 2U
#define LL_DAC_DELAY_STARTUP_VOLTAGE_SETTLING_US 8U
#define LL_DAC_DMA_REG_DATA_12BITS_RIGHT_ALIGNED 0U
#define LL_DAC_NOISE_LFSR_UNMASK_BIT0 0x00000000U
#define LL_DAC_OUTPUT_BUFFER_DISABLE (DAC_MCR_MODE1_1)
#define LL_DAC_OUTPUT_BUFFER_ENABLE 0x00000000U
#define LL_DAC_OUTPUT_CONNECT_GPIO 0x00000000U
#define LL_DAC_OUTPUT_CONNECT_INTERNAL (DAC_MCR_MODE1_0)
#define LL_DAC_OUTPUT_MODE_NORMAL 0x00000000U
#define LL_DAC_OUTPUT_MODE_SAMPLE_AND_HOLD (DAC_MCR_MODE1_2)
#define LL_DAC_SIGNED_FORMAT_DISABLE 0x00000000U
#define LL_DAC_TRIG_EXT_EXTI_LINE9 (DAC_CR_TSEL1_2 | DAC_CR_TSEL1_1)
#define LL_DAC_TRIG_EXT_TIM15_TRGO (DAC_CR_TSEL1_1 | DAC_CR_TSEL1_0)
#define LL_DAC_TRIG_EXT_TIM1_TRGO (DAC_CR_TSEL1_0)
#define LL_DAC_TRIG_EXT_TIM2_TRGO (DAC_CR_TSEL1_2)
#define LL_DAC_TRIG_EXT_TIM3_TRGO (DAC_CR_TSEL1_3)
#define LL_DAC_TRIG_EXT_TIM4_TRGO (DAC_CR_TSEL1_2 | DAC_CR_TSEL1_0)
#define LL_DAC_TRIG_EXT_TIM6_TRGO (DAC_CR_TSEL1_2 | DAC_CR_TSEL1_1 | DAC_CR_TSEL1_0)
#define LL_DAC_TRIG_EXT_TIM7_TRGO (DAC_CR_TSEL1_1)
#define LL_DAC_TRIG_EXT_TIM8_TRGO (DAC_CR_TSEL1_0)
#define LL_DAC_TRIG_SOFTWARE 0x00000000U
#define LL_DAC_WAVE_AUTO_GENERATION_NONE 0x00000000U


struct LL_DAC_InitTypeDef {
	uint32 TriggerSource;
	uint32 TriggerSource2;
	uint32 WaveAutoGeneration;
	uint32 WaveAutoGenerationConfig;
	uint32 OutputBuffer;
	uint32 OutputConnection;
	uint32 OutputMode;
};


// LL_DAC_DeInit() resets the whole DAC, both channels. The adapter must not call it, and a test checks the record of calls.
inline std::vector<const DAC_TypeDef *> simDacDeInitCalls;

inline ErrorStatus LL_DAC_DeInit(const DAC_TypeDef *DACx) {
	simDacDeInitCalls.push_back(DACx);
	return SUCCESS;
}

// The vendor LL_DAC_Init() writes the trigger selection of the channel it is given, and no other channel's field. The shim
// keeps that: the trigger constants are the channel 1 codes, and channel 2 shifts them to its own TSEL2 field. As in the vendor
// code (stm32g4xx_ll_dac.c line 313 and lines 386 to 387), a channel that is enabled is not written, and the call returns ERROR.
inline ErrorStatus LL_DAC_Init(DAC_TypeDef *DACx, uint32 DAC_Channel, const LL_DAC_InitTypeDef *init) {
	uint32 enableBit = DAC_Channel == LL_DAC_CHANNEL_2 ? DAC_CR_EN2 : DAC_CR_EN1;
	if ((DACx->CR & enableBit) != 0) {
		return ERROR;
	}

	uint32 shift = DAC_Channel == LL_DAC_CHANNEL_2 ? 16U : 0U;
	uint32 mask = DAC_CR_TSEL1 << shift;
	DACx->CR = (DACx->CR & ~mask) | ((init->TriggerSource << shift) & mask);
	return SUCCESS;
}
inline void LL_DAC_SetSignedFormat(DAC_TypeDef *, uint32, uint32) { }
inline void LL_DAC_DisableDMADoubleDataMode(DAC_TypeDef *, uint32) { }

inline uint32 DacEnableBit(uint32 channel) { return channel == LL_DAC_CHANNEL_2 ? DAC_CR_EN2 : DAC_CR_EN1; }
inline uint32 DacTriggerBit(uint32 channel) { return channel == LL_DAC_CHANNEL_2 ? DAC_CR_TEN2 : DAC_CR_TEN1; }
inline uint32 DacDmaRequestBit(uint32 channel) { return channel == LL_DAC_CHANNEL_2 ? DAC_CR_DMAEN2 : DAC_CR_DMAEN1; }
inline uint32 DacUnderrunEnableBit(uint32 channel) { return channel == LL_DAC_CHANNEL_2 ? DAC_CR_DMAUDRIE2 : DAC_CR_DMAUDRIE1; }

inline void LL_DAC_Enable(DAC_TypeDef *DACx, uint32 DAC_Channel) { DACx->CR |= DacEnableBit(DAC_Channel); }
inline void LL_DAC_Disable(DAC_TypeDef *DACx, uint32 DAC_Channel) { DACx->CR &= ~DacEnableBit(DAC_Channel); }
inline uint32 LL_DAC_IsEnabled(const DAC_TypeDef *DACx, uint32 DAC_Channel) { return (DACx->CR & DacEnableBit(DAC_Channel)) != 0; }
inline void LL_DAC_EnableTrigger(DAC_TypeDef *DACx, uint32 DAC_Channel) { DACx->CR |= DacTriggerBit(DAC_Channel); }
inline void LL_DAC_DisableTrigger(DAC_TypeDef *DACx, uint32 DAC_Channel) { DACx->CR &= ~DacTriggerBit(DAC_Channel); }
inline void LL_DAC_EnableDMAReq(DAC_TypeDef *DACx, uint32 DAC_Channel) { DACx->CR |= DacDmaRequestBit(DAC_Channel); }
inline void LL_DAC_DisableDMAReq(DAC_TypeDef *DACx, uint32 DAC_Channel) { DACx->CR &= ~DacDmaRequestBit(DAC_Channel); }

inline void LL_DAC_ConvertData12RightAligned(DAC_TypeDef *DACx, uint32 DAC_Channel, uint32 Data) {
	if (DAC_Channel == LL_DAC_CHANNEL_2) {
		DACx->DHR12R2 = Data;
	} else {
		DACx->DHR12R1 = Data;
	}
}

inline uint32 LL_DAC_DMA_GetRegAddr(const DAC_TypeDef *DACx, uint32 DAC_Channel, uint32) {
	const uint32 *holding = DAC_Channel == LL_DAC_CHANNEL_2 ? &DACx->DHR12R2 : &DACx->DHR12R1;
	return static_cast<uint32>(reinterpret_cast<std::uintptr_t>(holding));
}

inline void LL_DAC_EnableIT_DMAUDR1(DAC_TypeDef *DACx) { DACx->CR |= DAC_CR_DMAUDRIE1; }
inline void LL_DAC_DisableIT_DMAUDR1(DAC_TypeDef *DACx) { DACx->CR &= ~DAC_CR_DMAUDRIE1; }
inline uint32 LL_DAC_IsEnabledIT_DMAUDR1(const DAC_TypeDef *DACx) { return (DACx->CR & DAC_CR_DMAUDRIE1) != 0; }
inline uint32 LL_DAC_IsActiveFlag_DMAUDR1(const DAC_TypeDef *DACx) { return (DACx->SR & DAC_SR_DMAUDR1) != 0; }
inline void LL_DAC_ClearFlag_DMAUDR1(DAC_TypeDef *DACx) { DACx->SR &= ~DAC_SR_DMAUDR1; }

inline void LL_DAC_EnableIT_DMAUDR2(DAC_TypeDef *DACx) { DACx->CR |= DAC_CR_DMAUDRIE2; }
inline void LL_DAC_DisableIT_DMAUDR2(DAC_TypeDef *DACx) { DACx->CR &= ~DAC_CR_DMAUDRIE2; }
inline uint32 LL_DAC_IsEnabledIT_DMAUDR2(const DAC_TypeDef *DACx) { return (DACx->CR & DAC_CR_DMAUDRIE2) != 0; }
inline uint32 LL_DAC_IsActiveFlag_DMAUDR2(const DAC_TypeDef *DACx) { return (DACx->SR & DAC_SR_DMAUDR2) != 0; }
inline void LL_DAC_ClearFlag_DMAUDR2(DAC_TypeDef *DACx) { DACx->SR &= ~DAC_SR_DMAUDR2; }
