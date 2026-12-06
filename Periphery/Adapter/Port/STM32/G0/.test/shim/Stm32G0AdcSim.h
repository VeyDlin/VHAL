#pragma once
// Register model of the G0 ADC and DMA for the host tests. It has the LL names that ADCAdapterG0.h and DMAAdapterG0.h reach. The
// analog watchdog and the end-of-sampling interrupt are modelled by their RM0444 bits (ISR, IER, CFGR1, AWDxTR, AWDxCR), which the
// tests read and write. Every other LL name is a no-op or zero, because no test path under test reads it. The clock comes from the
// F4 host shim, which the test build puts on its include path.
#include <System/System.h>
#include <SimTick.h>
#include <vector>


typedef enum {
	SUCCESS = 0,
	ERROR = 1
} ErrorStatus;


// The register fields the adapter touches. The names follow the CMSIS G0 ADC structure.
struct ADC_TypeDef {
	uint32 ISR = 0;
	uint32 IER = 0;
	uint32 CR = 0;
	uint32 CFGR1 = 0;
	uint32 CFGR2 = 0;
	uint32 AWD1TR = 0;
	uint32 AWD2TR = 0;
	uint32 AWD3TR = 0;
	uint32 AWD2CR = 0;
	uint32 AWD3CR = 0;
	uint32 DR = 0;
};


struct ADC_Common_TypeDef {
	uint32 CCR = 0;
};


struct DMA_TypeDef {
	uint32 ISR = 0;
	uint32 IFCR = 0;
};


inline DMA_TypeDef dmaModelDma1;
#define DMA1 (&dmaModelDma1)

// The channel reset that the DMA adapter header names. The ADC tests do not reset a channel, so it does nothing here.
inline ErrorStatus LL_DMA_DeInit(DMA_TypeDef *, uint32) {
	return SUCCESS;
}
#define __LL_ADC_COMMON_INSTANCE(adc)  (static_cast<ADC_Common_TypeDef *>(nullptr))


// Register bits (RM0444 sections 15.12.x). The watchdog 1 channel selection is AWD1CH in CFGR1, and the watchdogs 2 and 3 take a
// bit per channel in AWD2CR and AWD3CR.
#define ADC_ISR_EOSMP    (1U << 1)
#define ADC_ISR_EOC      (1U << 2)
#define ADC_ISR_AWD1     (1U << 7)
#define ADC_ISR_AWD2     (1U << 8)
#define ADC_ISR_AWD3     (1U << 9)
#define ADC_IER_EOSMPIE  (1U << 1)
#define ADC_IER_OVRIE    (1U << 4)
#define ADC_IER_AWD1IE   (1U << 7)
#define ADC_IER_AWD2IE   (1U << 8)
#define ADC_IER_AWD3IE   (1U << 9)
#define ADC_CFGR1_AWD1SGL (1U << 22)
#define ADC_CFGR1_AWD1EN  (1U << 23)
#define ADC_CFGR1_AWD1CH  (0x1FU << 26)
#define ADC_CFGR1_AWD1CH_Pos 26U
#define ADC_CFGR1_EXTEN_0    (1U << 10)
#define ADC_CFGR1_EXTEN_Msk  (3U << 10)
#define LL_ADC_REG_TRIG_EXT_RISING (ADC_CFGR1_EXTEN_0)
#define ADC_CR_ADEN          (1U << 0)
#define ADC_CR_ADSTART       (1U << 2)


struct LL_ADC_InitTypeDef {
	uint32 Clock = 0;
	uint32 Resolution = 0;
	uint32 DataAlignment = 0;
	uint32 LowPowerMode = 0;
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
	uint32 Overrun = 0;
};


// LL constants. The channel constants are the channel numbers; the others are zero, since no test path reads them.
#define LL_ADC_CHANNEL_0                               0U
#define LL_ADC_CHANNEL_1                               1U
#define LL_ADC_CHANNEL_2                               2U
#define LL_ADC_CHANNEL_3                               3U
#define LL_ADC_CHANNEL_4                               4U
#define LL_ADC_CHANNEL_5                               5U
#define LL_ADC_CHANNEL_6                               6U
#define LL_ADC_CHANNEL_7                               7U
#define LL_ADC_CHANNEL_8                               8U
#define LL_ADC_CHANNEL_9                               9U
#define LL_ADC_CHANNEL_10                              10U
#define LL_ADC_CHANNEL_11                              11U
#define LL_ADC_CHANNEL_12                              12U
#define LL_ADC_CHANNEL_13                              13U
#define LL_ADC_CHANNEL_14                              14U
#define LL_ADC_CHANNEL_15                              15U
#define LL_ADC_CHANNEL_16                              16U
#define LL_ADC_CHANNEL_17                              17U
#define LL_ADC_CHANNEL_18                              18U
#define LL_ADC_CLOCK_FREQ_MODE_HIGH                    0U
#define LL_ADC_CLOCK_SYNC_PCLK_DIV2                    0U
#define LL_ADC_CLOCK_SYNC_PCLK_DIV4                    0U
#define LL_ADC_DATA_ALIGN_LEFT                         0U
#define LL_ADC_DATA_ALIGN_RIGHT                        0U
#define LL_ADC_DELAY_INTERNAL_REGUL_STAB_US            0U
#define LL_ADC_DMA_REG_REGULAR_DATA                    0U
#define LL_ADC_LP_MODE_NONE                            0U
#define LL_ADC_OVS_DISABLE                             0U
#define LL_ADC_REG_CONV_CONTINUOUS                     0U
#define LL_ADC_REG_CONV_SINGLE                         0U
#define LL_ADC_REG_DMA_TRANSFER_NONE                   0U
#define LL_ADC_REG_DMA_TRANSFER_UNLIMITED              0U
#define LL_ADC_REG_OVR_DATA_PRESERVED                  0U
#define LL_ADC_REG_RANK_1                              0U
#define LL_ADC_REG_RANK_2                              0U
#define LL_ADC_REG_RANK_3                              0U
#define LL_ADC_REG_RANK_4                              0U
#define LL_ADC_REG_RANK_5                              0U
#define LL_ADC_REG_RANK_6                              0U
#define LL_ADC_REG_RANK_7                              0U
#define LL_ADC_REG_RANK_8                              0U
#define LL_ADC_REG_SEQ_CONFIGURABLE                    0U
#define LL_ADC_REG_SEQ_DISCONT_DISABLE                 0U
#define LL_ADC_REG_SEQ_SCAN_DISABLE                    0U
#define LL_ADC_REG_SEQ_SCAN_ENABLE_2RANKS              0U
#define LL_ADC_REG_SEQ_SCAN_ENABLE_3RANKS              0U
#define LL_ADC_REG_SEQ_SCAN_ENABLE_4RANKS              0U
#define LL_ADC_REG_SEQ_SCAN_ENABLE_5RANKS              0U
#define LL_ADC_REG_SEQ_SCAN_ENABLE_6RANKS              0U
#define LL_ADC_REG_SEQ_SCAN_ENABLE_7RANKS              0U
#define LL_ADC_REG_SEQ_SCAN_ENABLE_8RANKS              0U
#define LL_ADC_REG_TRIG_EXT_EXTI_LINE11                0U
#define LL_ADC_REG_TRIG_EXT_TIM15_TRGO                 0U
#define LL_ADC_REG_TRIG_EXT_TIM1_CH4                   0U
#define LL_ADC_REG_TRIG_EXT_TIM1_TRGO2                 0U
#define LL_ADC_REG_TRIG_EXT_TIM2_TRGO                  0U
#define LL_ADC_REG_TRIG_EXT_TIM3_TRGO                  0U
#define LL_ADC_REG_TRIG_EXT_TIM4_TRGO                  0U
#define LL_ADC_REG_TRIG_EXT_TIM6_TRGO                  0U
#define LL_ADC_REG_TRIG_SOFTWARE                       0U
#define LL_ADC_RESOLUTION_10B                          0U
#define LL_ADC_RESOLUTION_12B                          0U
#define LL_ADC_RESOLUTION_6B                           0U
#define LL_ADC_RESOLUTION_8B                           0U
#define LL_ADC_SAMPLINGTIME_160CYCLES_5                0U
#define LL_ADC_SAMPLINGTIME_19CYCLES_5                 0U
#define LL_ADC_SAMPLINGTIME_1CYCLE_5                   0U
#define LL_ADC_SAMPLINGTIME_39CYCLES_5                 0U
#define LL_ADC_SAMPLINGTIME_3CYCLES_5                  0U
#define LL_ADC_SAMPLINGTIME_79CYCLES_5                 0U
#define LL_ADC_SAMPLINGTIME_7CYCLES_5                  0U
#define LL_ADC_SAMPLINGTIME_COMMON_1                   0U
#define LL_ADC_SAMPLINGTIME_COMMON_2                   0U
#define LL_DMAMUX_REQ_ADC1                             0U
#define LL_DMAMUX_REQ_AES_IN                           0U
#define LL_DMAMUX_REQ_AES_OUT                          0U
#define LL_DMAMUX_REQ_DAC1_CH1                         0U
#define LL_DMAMUX_REQ_DAC1_CH2                         0U
#define LL_DMAMUX_REQ_GENERATOR0                       0U
#define LL_DMAMUX_REQ_GENERATOR1                       0U
#define LL_DMAMUX_REQ_GENERATOR2                       0U
#define LL_DMAMUX_REQ_GENERATOR3                       0U
#define LL_DMAMUX_REQ_I2C1_RX                          0U
#define LL_DMAMUX_REQ_I2C1_TX                          0U
#define LL_DMAMUX_REQ_I2C2_RX                          0U
#define LL_DMAMUX_REQ_I2C2_TX                          0U
#define LL_DMAMUX_REQ_I2C3_RX                          0U
#define LL_DMAMUX_REQ_I2C3_TX                          0U
#define LL_DMAMUX_REQ_LPUART1_RX                       0U
#define LL_DMAMUX_REQ_LPUART1_TX                       0U
#define LL_DMAMUX_REQ_LPUART2_RX                       0U
#define LL_DMAMUX_REQ_LPUART2_TX                       0U
#define LL_DMAMUX_REQ_MEM2MEM                          0U
#define LL_DMAMUX_REQ_SPI1_RX                          0U
#define LL_DMAMUX_REQ_SPI1_TX                          0U
#define LL_DMAMUX_REQ_SPI2_RX                          0U
#define LL_DMAMUX_REQ_SPI2_TX                          0U
#define LL_DMAMUX_REQ_SPI3_RX                          0U
#define LL_DMAMUX_REQ_SPI3_TX                          0U
#define LL_DMAMUX_REQ_TIM15_CH1                        0U
#define LL_DMAMUX_REQ_TIM15_CH2                        0U
#define LL_DMAMUX_REQ_TIM15_TRIG_COM                   0U
#define LL_DMAMUX_REQ_TIM15_UP                         0U
#define LL_DMAMUX_REQ_TIM16_CH1                        0U
#define LL_DMAMUX_REQ_TIM16_COM                        0U
#define LL_DMAMUX_REQ_TIM16_UP                         0U
#define LL_DMAMUX_REQ_TIM17_CH1                        0U
#define LL_DMAMUX_REQ_TIM17_COM                        0U
#define LL_DMAMUX_REQ_TIM17_UP                         0U
#define LL_DMAMUX_REQ_TIM1_CH1                         0U
#define LL_DMAMUX_REQ_TIM1_CH2                         0U
#define LL_DMAMUX_REQ_TIM1_CH3                         0U
#define LL_DMAMUX_REQ_TIM1_CH4                         0U
#define LL_DMAMUX_REQ_TIM1_TRIG_COM                    0U
#define LL_DMAMUX_REQ_TIM1_UP                          0U
#define LL_DMAMUX_REQ_TIM2_CH1                         0U
#define LL_DMAMUX_REQ_TIM2_CH2                         0U
#define LL_DMAMUX_REQ_TIM2_CH3                         0U
#define LL_DMAMUX_REQ_TIM2_CH4                         0U
#define LL_DMAMUX_REQ_TIM2_TRIG                        0U
#define LL_DMAMUX_REQ_TIM2_UP                          0U
#define LL_DMAMUX_REQ_TIM3_CH1                         0U
#define LL_DMAMUX_REQ_TIM3_CH2                         0U
#define LL_DMAMUX_REQ_TIM3_CH3                         0U
#define LL_DMAMUX_REQ_TIM3_CH4                         0U
#define LL_DMAMUX_REQ_TIM3_TRIG                        0U
#define LL_DMAMUX_REQ_TIM3_UP                          0U
#define LL_DMAMUX_REQ_TIM4_CH1                         0U
#define LL_DMAMUX_REQ_TIM4_CH2                         0U
#define LL_DMAMUX_REQ_TIM4_CH3                         0U
#define LL_DMAMUX_REQ_TIM4_CH4                         0U
#define LL_DMAMUX_REQ_TIM4_TRIG                        0U
#define LL_DMAMUX_REQ_TIM4_UP                          0U
#define LL_DMAMUX_REQ_TIM6_UP                          0U
#define LL_DMAMUX_REQ_TIM7_UP                          0U
#define LL_DMAMUX_REQ_UCPD1_RX                         0U
#define LL_DMAMUX_REQ_UCPD1_TX                         0U
#define LL_DMAMUX_REQ_UCPD2_RX                         0U
#define LL_DMAMUX_REQ_UCPD2_TX                         0U
#define LL_DMAMUX_REQ_USART1_RX                        0U
#define LL_DMAMUX_REQ_USART1_TX                        0U
#define LL_DMAMUX_REQ_USART2_RX                        0U
#define LL_DMAMUX_REQ_USART2_TX                        0U
#define LL_DMAMUX_REQ_USART3_RX                        0U
#define LL_DMAMUX_REQ_USART3_TX                        0U
#define LL_DMAMUX_REQ_USART4_RX                        0U
#define LL_DMAMUX_REQ_USART4_TX                        0U
#define LL_DMAMUX_REQ_USART5_RX                        0U
#define LL_DMAMUX_REQ_USART5_TX                        0U
#define LL_DMAMUX_REQ_USART6_RX                        0U
#define LL_DMAMUX_REQ_USART6_TX                        0U
#define LL_DMA_CHANNEL_1                               0U
#define LL_DMA_DIRECTION_MEMORY_TO_MEMORY              0U
#define LL_DMA_DIRECTION_MEMORY_TO_PERIPH              0U
#define LL_DMA_DIRECTION_PERIPH_TO_MEMORY              0U
#define LL_DMA_MDATAALIGN_BYTE                         0U
#define LL_DMA_MDATAALIGN_HALFWORD                     0U
#define LL_DMA_MDATAALIGN_WORD                         0U
#define LL_DMA_MEMORY_INCREMENT                        0U
#define LL_DMA_MODE_CIRCULAR                           0U
#define LL_DMA_MODE_NORMAL                             0U
#define LL_DMA_PDATAALIGN_BYTE                         0U
#define LL_DMA_PDATAALIGN_HALFWORD                     0U
#define LL_DMA_PDATAALIGN_WORD                         0U
#define LL_DMA_PERIPH_INCREMENT                        0U
#define LL_DMA_PERIPH_NOINCREMENT                      0U
#define LL_DMA_PRIORITY_HIGH                           0U
#define LL_DMA_PRIORITY_LOW                            0U
#define LL_DMA_PRIORITY_MEDIUM                         0U
#define LL_DMA_PRIORITY_VERYHIGH                       0U
// LL functions. The analog watchdog and end-of-sampling functions below act on the registers; the others do nothing.
inline ErrorStatus LL_ADC_Init(ADC_TypeDef *, LL_ADC_InitTypeDef *) { return SUCCESS; }

// Each reset LL_ADC_DeInit ran, in call order. The reset clears the instance registers, as the vendor does for the instance alone.
inline std::vector<const ADC_TypeDef *> simAdcDeInitCalls;
inline ErrorStatus LL_ADC_DeInit(ADC_TypeDef *adc) {
	simAdcDeInitCalls.push_back(adc);
	*adc = ADC_TypeDef();
	return SUCCESS;
}
inline ErrorStatus LL_ADC_CommonInit(ADC_Common_TypeDef *, LL_ADC_CommonInitTypeDef *) { return SUCCESS; }
inline ErrorStatus LL_ADC_REG_Init(ADC_TypeDef *, LL_ADC_REG_InitTypeDef *) { return SUCCESS; }
inline uint32 LL_ADC_IsEnabled(ADC_TypeDef *adc) { return (adc->CR & ADC_CR_ADEN) != 0; }
inline void LL_ADC_Enable(ADC_TypeDef *adc) { adc->CR |= ADC_CR_ADEN; }
inline void LL_ADC_REG_StartConversion(ADC_TypeDef *adc) { adc->CR |= ADC_CR_ADSTART; }
inline uint32 LL_ADC_REG_IsTriggerSourceSWStart(ADC_TypeDef *adc) { return (adc->CFGR1 & ADC_CFGR1_EXTEN_Msk) == LL_ADC_REG_TRIG_SOFTWARE; }
inline void LL_ADC_REG_SetTriggerEdge(ADC_TypeDef *adc, uint32 edge) { adc->CFGR1 = (adc->CFGR1 & ~ADC_CFGR1_EXTEN_Msk) | edge; }
inline uint16 LL_ADC_REG_ReadConversionData12(ADC_TypeDef *adc) { return static_cast<uint16>(adc->DR); }
inline uint32 LL_ADC_IsActiveFlag_EOC(ADC_TypeDef *) { return 1U; }
inline uint32 LL_ADC_IsEnabledIT_EOC(ADC_TypeDef *) { return 0; }
inline void LL_ADC_ClearFlag_EOC(ADC_TypeDef *) { }

// The watchdogs. The thresholds of watchdog 1 are AWD1TR, of watchdogs 2 and 3 AWD2TR and AWD3TR (12 bits each, HT in bits
// 27:16 and LT in bits 11:0).
inline uint32 LL_ADC_IsActiveFlag_AWD1(ADC_TypeDef *adc) { return (adc->ISR & ADC_ISR_AWD1) != 0; }
inline uint32 LL_ADC_IsActiveFlag_AWD2(ADC_TypeDef *adc) { return (adc->ISR & ADC_ISR_AWD2) != 0; }
inline uint32 LL_ADC_IsActiveFlag_AWD3(ADC_TypeDef *adc) { return (adc->ISR & ADC_ISR_AWD3) != 0; }
inline uint32 LL_ADC_IsEnabledIT_AWD1(ADC_TypeDef *adc) { return (adc->IER & ADC_IER_AWD1IE) != 0; }
inline uint32 LL_ADC_IsEnabledIT_AWD2(ADC_TypeDef *adc) { return (adc->IER & ADC_IER_AWD2IE) != 0; }
inline uint32 LL_ADC_IsEnabledIT_AWD3(ADC_TypeDef *adc) { return (adc->IER & ADC_IER_AWD3IE) != 0; }
inline void LL_ADC_ClearFlag_AWD1(ADC_TypeDef *adc) { adc->ISR &= ~ADC_ISR_AWD1; }
inline void LL_ADC_ClearFlag_AWD2(ADC_TypeDef *adc) { adc->ISR &= ~ADC_ISR_AWD2; }
inline void LL_ADC_ClearFlag_AWD3(ADC_TypeDef *adc) { adc->ISR &= ~ADC_ISR_AWD3; }
inline void LL_ADC_EnableIT_AWD1(ADC_TypeDef *adc) { adc->IER |= ADC_IER_AWD1IE; }
inline void LL_ADC_EnableIT_AWD2(ADC_TypeDef *adc) { adc->IER |= ADC_IER_AWD2IE; }
inline void LL_ADC_EnableIT_AWD3(ADC_TypeDef *adc) { adc->IER |= ADC_IER_AWD3IE; }
inline void LL_ADC_DisableIT_AWD1(ADC_TypeDef *adc) { adc->IER &= ~ADC_IER_AWD1IE; }
inline void LL_ADC_DisableIT_AWD2(ADC_TypeDef *adc) { adc->IER &= ~ADC_IER_AWD2IE; }
inline void LL_ADC_DisableIT_AWD3(ADC_TypeDef *adc) { adc->IER &= ~ADC_IER_AWD3IE; }

inline uint32 LL_ADC_IsEnabledIT_OVR(ADC_TypeDef *adc) { return (adc->IER & ADC_IER_OVRIE) != 0; }
inline void LL_ADC_EnableIT_OVR(ADC_TypeDef *adc) { adc->IER |= ADC_IER_OVRIE; }
inline void LL_ADC_DisableIT_OVR(ADC_TypeDef *adc) { adc->IER &= ~ADC_IER_OVRIE; }

// The end-of-sampling flag and interrupt (RM0444 IER and ISR bit 1).
inline uint32 LL_ADC_IsActiveFlag_EOSMP(ADC_TypeDef *adc) { return (adc->ISR & ADC_ISR_EOSMP) != 0; }
inline uint32 LL_ADC_IsEnabledIT_EOSMP(ADC_TypeDef *adc) { return (adc->IER & ADC_IER_EOSMPIE) != 0; }
inline void LL_ADC_ClearFlag_EOSMP(ADC_TypeDef *adc) { adc->ISR &= ~ADC_ISR_EOSMP; }
inline void LL_ADC_EnableIT_EOSMP(ADC_TypeDef *adc) { adc->IER |= ADC_IER_EOSMPIE; }
inline void LL_ADC_DisableIT_EOSMP(ADC_TypeDef *adc) { adc->IER &= ~ADC_IER_EOSMPIE; }

// Functions that do nothing on the host.
template <typename... Args>
inline void LL_ADC_ClearFlag_ADRDY(Args&&...) { }
template <typename... Args>
inline void LL_ADC_ClearFlag_CCRDY(Args&&...) { }
template <typename... Args>
inline void LL_ADC_ClearFlag_EOS(Args&&...) { }
template <typename... Args>
inline void LL_ADC_ClearFlag_OVR(Args&&...) { }
inline void LL_ADC_Disable(ADC_TypeDef *adc) { adc->CR &= ~ADC_CR_ADEN; }
template <typename... Args>
inline void LL_ADC_DisableIT_EOC(Args&&...) { }
template <typename... Args>
inline void LL_ADC_DisableIT_EOS(Args&&...) { }

template <typename... Args>
inline void LL_ADC_EnableIT_EOC(Args&&...) { }
template <typename... Args>
inline void LL_ADC_EnableIT_EOS(Args&&...) { }

template <typename... Args>
inline void LL_ADC_EnableInternalRegulator(Args&&...) { }
template <typename... Args>
inline void LL_ADC_REG_SetDMATransfer(Args&&...) { }
template <typename... Args>
inline void LL_ADC_REG_SetSequencerConfigurable(Args&&...) { }
template <typename... Args>
inline void LL_ADC_REG_SetSequencerRanks(Args&&...) { }
template <typename... Args>
inline void LL_ADC_SetCalibrationFactor(Args&&...) { }
template <typename... Args>
inline void LL_ADC_SetChannelSamplingTime(Args&&...) { }
template <typename... Args>
inline void LL_ADC_SetLowPowerMode(Args&&...) { }
template <typename... Args>
inline void LL_ADC_SetOverSamplingScope(Args&&...) { }
template <typename... Args>
inline void LL_ADC_SetSamplingTimeCommonChannels(Args&&...) { }
template <typename... Args>
inline void LL_ADC_SetTriggerFrequencyMode(Args&&...) { }
template <typename... Args>
inline void LL_ADC_StartCalibration(Args&&...) { }
template <typename... Args>
inline void LL_DMA_ClearFlag_HT1(Args&&...) { }
template <typename... Args>
inline void LL_DMA_ClearFlag_HT2(Args&&...) { }
template <typename... Args>
inline void LL_DMA_ClearFlag_HT3(Args&&...) { }
template <typename... Args>
inline void LL_DMA_ClearFlag_HT4(Args&&...) { }
template <typename... Args>
inline void LL_DMA_ClearFlag_HT5(Args&&...) { }
template <typename... Args>
inline void LL_DMA_ClearFlag_HT6(Args&&...) { }
template <typename... Args>
inline void LL_DMA_ClearFlag_HT7(Args&&...) { }
template <typename... Args>
inline void LL_DMA_ClearFlag_TC1(Args&&...) { }
template <typename... Args>
inline void LL_DMA_ClearFlag_TC2(Args&&...) { }
template <typename... Args>
inline void LL_DMA_ClearFlag_TC3(Args&&...) { }
template <typename... Args>
inline void LL_DMA_ClearFlag_TC4(Args&&...) { }
template <typename... Args>
inline void LL_DMA_ClearFlag_TC5(Args&&...) { }
template <typename... Args>
inline void LL_DMA_ClearFlag_TC6(Args&&...) { }
template <typename... Args>
inline void LL_DMA_ClearFlag_TC7(Args&&...) { }
template <typename... Args>
inline void LL_DMA_ClearFlag_TE1(Args&&...) { }
template <typename... Args>
inline void LL_DMA_ClearFlag_TE2(Args&&...) { }
template <typename... Args>
inline void LL_DMA_ClearFlag_TE3(Args&&...) { }
template <typename... Args>
inline void LL_DMA_ClearFlag_TE4(Args&&...) { }
template <typename... Args>
inline void LL_DMA_ClearFlag_TE5(Args&&...) { }
template <typename... Args>
inline void LL_DMA_ClearFlag_TE6(Args&&...) { }
template <typename... Args>
inline void LL_DMA_ClearFlag_TE7(Args&&...) { }
template <typename... Args>
inline void LL_DMA_DisableChannel(Args&&...) { }
template <typename... Args>
inline void LL_DMA_DisableIT_HT(Args&&...) { }
template <typename... Args>
inline void LL_DMA_DisableIT_TC(Args&&...) { }
template <typename... Args>
inline void LL_DMA_DisableIT_TE(Args&&...) { }
template <typename... Args>
inline void LL_DMA_EnableChannel(Args&&...) { }
template <typename... Args>
inline void LL_DMA_EnableIT_HT(Args&&...) { }
template <typename... Args>
inline void LL_DMA_EnableIT_TC(Args&&...) { }
template <typename... Args>
inline void LL_DMA_EnableIT_TE(Args&&...) { }
template <typename... Args>
inline uint32 LL_DMA_IsActiveFlag_HT1(Args&&...) { return 0U; }
template <typename... Args>
inline uint32 LL_DMA_IsActiveFlag_HT2(Args&&...) { return 0U; }
template <typename... Args>
inline uint32 LL_DMA_IsActiveFlag_HT3(Args&&...) { return 0U; }
template <typename... Args>
inline uint32 LL_DMA_IsActiveFlag_HT4(Args&&...) { return 0U; }
template <typename... Args>
inline uint32 LL_DMA_IsActiveFlag_HT5(Args&&...) { return 0U; }
template <typename... Args>
inline uint32 LL_DMA_IsActiveFlag_HT6(Args&&...) { return 0U; }
template <typename... Args>
inline uint32 LL_DMA_IsActiveFlag_HT7(Args&&...) { return 0U; }
template <typename... Args>
inline uint32 LL_DMA_IsActiveFlag_TC1(Args&&...) { return 0U; }
template <typename... Args>
inline uint32 LL_DMA_IsActiveFlag_TC2(Args&&...) { return 0U; }
template <typename... Args>
inline uint32 LL_DMA_IsActiveFlag_TC3(Args&&...) { return 0U; }
template <typename... Args>
inline uint32 LL_DMA_IsActiveFlag_TC4(Args&&...) { return 0U; }
template <typename... Args>
inline uint32 LL_DMA_IsActiveFlag_TC5(Args&&...) { return 0U; }
template <typename... Args>
inline uint32 LL_DMA_IsActiveFlag_TC6(Args&&...) { return 0U; }
template <typename... Args>
inline uint32 LL_DMA_IsActiveFlag_TC7(Args&&...) { return 0U; }
template <typename... Args>
inline uint32 LL_DMA_IsActiveFlag_TE1(Args&&...) { return 0U; }
template <typename... Args>
inline uint32 LL_DMA_IsActiveFlag_TE2(Args&&...) { return 0U; }
template <typename... Args>
inline uint32 LL_DMA_IsActiveFlag_TE3(Args&&...) { return 0U; }
template <typename... Args>
inline uint32 LL_DMA_IsActiveFlag_TE4(Args&&...) { return 0U; }
template <typename... Args>
inline uint32 LL_DMA_IsActiveFlag_TE5(Args&&...) { return 0U; }
template <typename... Args>
inline uint32 LL_DMA_IsActiveFlag_TE6(Args&&...) { return 0U; }
template <typename... Args>
inline uint32 LL_DMA_IsActiveFlag_TE7(Args&&...) { return 0U; }
template <typename... Args>
inline uint32 LL_DMA_IsEnabledChannel(Args&&...) { return 0U; }
template <typename... Args>
inline uint32 LL_DMA_IsEnabledIT_HT(Args&&...) { return 0U; }
template <typename... Args>
inline uint32 LL_DMA_IsEnabledIT_TC(Args&&...) { return 0U; }
template <typename... Args>
inline uint32 LL_DMA_IsEnabledIT_TE(Args&&...) { return 0U; }
template <typename... Args>
inline void LL_DMA_SetChannelPriorityLevel(Args&&...) { }
template <typename... Args>
inline void LL_DMA_SetDataLength(Args&&...) { }
template <typename... Args>
inline void LL_DMA_SetDataTransferDirection(Args&&...) { }
template <typename... Args>
inline void LL_DMA_SetMemoryAddress(Args&&...) { }
template <typename... Args>
inline void LL_DMA_SetMemoryIncMode(Args&&...) { }
template <typename... Args>
inline void LL_DMA_SetMemorySize(Args&&...) { }
template <typename... Args>
inline void LL_DMA_SetMode(Args&&...) { }
template <typename... Args>
inline void LL_DMA_SetPeriphAddress(Args&&...) { }
template <typename... Args>
inline void LL_DMA_SetPeriphIncMode(Args&&...) { }
template <typename... Args>
inline void LL_DMA_SetPeriphRequest(Args&&...) { }
template <typename... Args>
inline void LL_DMA_SetPeriphSize(Args&&...) { }

// Calls the headers make that no test path reads (the results default to zero).
template <typename... Args>
inline uint32 LL_ADC_DMA_GetRegAddr(Args&&...) { return 0U; }
template <typename... Args>
inline uint32 LL_ADC_GetCalibrationFactor(Args&&...) { return 0U; }
template <typename... Args>
inline uint32 LL_ADC_GetLowPowerMode(Args&&...) { return 0U; }
template <typename... Args>
inline uint32 LL_ADC_IsActiveFlag_CCRDY(Args&&...) { return 1U; }
template <typename... Args>
inline uint32 LL_ADC_IsActiveFlag_EOS(Args&&...) { return 0U; }
template <typename... Args>
inline uint32 LL_ADC_IsActiveFlag_OVR(Args&&...) { return 0U; }
template <typename... Args>
inline uint32 LL_ADC_IsCalibrationOnGoing(Args&&...) { return 0U; }
template <typename... Args>
inline uint32 LL_ADC_IsDisableOngoing(Args&&...) { return 0U; }
template <typename... Args>
inline uint32 LL_ADC_IsEnabledIT_CCRDY(Args&&...) { return 0U; }
template <typename... Args>
inline uint32 LL_ADC_IsEnabledIT_EOS(Args&&...) { return 0U; }

template <typename... Args>
inline uint32 LL_ADC_REG_GetDMATransfer(Args&&...) { return 0U; }
template <typename... Args>
inline uint32 LL_ADC_REG_IsConversionOngoing(Args&&...) { return 0U; }
