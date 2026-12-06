#pragma once
// Register model of the DMA controllers and the DMAMUX of the STM32G4 for the host tests. It has the channel registers of RM0440
// section 20 (CCR, CNDTR, CPAR and CMAR per channel), the ISR flags, the DMAMUX request register of each channel, and the LL functions
// and constants that DMAAdapterG4.h reaches, and nothing else. The names and signatures are those of the G4 LL and CMSIS headers.
//
// The model does not move data: a test sets the flags that the hardware would set and reads back what the adapter programmed.
// LL_DMA_DeInit() follows the vendor body of stm32g4xx_ll_dma.c: it resets the CCR, CNDTR, CPAR and CMAR of its channel, sets the
// DMAMUX request of its channel to MEM2MEM, and clears the global flag of its channel. Every call is recorded in simDeInitCalls.
#include <System/System.h>
#include <vector>


struct DMA_Channel_TypeDef {
	uint32 CCR = 0;
	uint32 CNDTR = 0;
	uint32 CPAR = 0;
	uint32 CMAR = 0;
};


struct DMA_TypeDef {
	uint32 ISR = 0;
	// Channel n is channels[n - 1].
	DMA_Channel_TypeDef channels[6];
};


struct DMAMUX_Channel_TypeDef {
	uint32 CCR = 0;
};


// The ErrorStatus of stm32g4xx.h: the LL functions return it as a value of 0 for SUCCESS and 1 for ERROR. The ADC model
// declares the same type, so the first of the two that is included declares it.
#ifndef VHAL_G4_SIM_ERROR_STATUS
#define VHAL_G4_SIM_ERROR_STATUS
typedef enum {
  SUCCESS = 0,
  ERROR = !SUCCESS
} ErrorStatus;
#endif


// One call of LL_DMA_DeInit(): the instance (1 for DMA1, 2 for DMA2) and the 0-based channel.
struct SimDeInitCall {
	uint32 instance;
	uint32 channel;
};


inline DMA_TypeDef simDma1;
inline DMA_TypeDef simDma2;
inline DMAMUX_Channel_TypeDef simDmamux[16];
inline std::vector<SimDeInitCall> simDeInitCalls;

// The status that the next LL_DMA_DeInit() returns. ERROR leaves the registers as they are, as a refused call does.
inline uint32 simDeInitResult = static_cast<uint32>(SUCCESS);

#define DMA1 (&simDma1)
#define DMA2 (&simDma2)
#define DMAMUX1_Channel0 (simDmamux)


// CCR bits, with the values of the G4 CMSIS header.
#define DMA_CCR_EN           (1U << 0)
#define DMA_CCR_TCIE         (1U << 1)
#define DMA_CCR_HTIE         (1U << 2)
#define DMA_CCR_TEIE         (1U << 3)
#define DMA_CCR_DIR          (1U << 4)
#define DMA_CCR_CIRC         (1U << 5)
#define DMA_CCR_PINC         (1U << 6)
#define DMA_CCR_MINC         (1U << 7)
#define DMA_CCR_PSIZE_0      (1U << 8)
#define DMA_CCR_PSIZE_1      (2U << 8)
#define DMA_CCR_MSIZE_0      (1U << 10)
#define DMA_CCR_MSIZE_1      (2U << 10)
#define DMA_CCR_PL_0         (1U << 12)
#define DMA_CCR_PL_1         (2U << 12)
#define DMA_CCR_MEM2MEM      (1U << 14)

#define DMAMUX_CxCR_DMAREQ_ID 0x0000007FU


// LL constants, with the values of the G4 LL header.
#define LL_DMA_DIRECTION_PERIPH_TO_MEMORY 0x00000000U
#define LL_DMA_DIRECTION_MEMORY_TO_PERIPH DMA_CCR_DIR
#define LL_DMA_DIRECTION_MEMORY_TO_MEMORY DMA_CCR_MEM2MEM
#define LL_DMA_MODE_NORMAL                0x00000000U
#define LL_DMA_MODE_CIRCULAR              DMA_CCR_CIRC
#define LL_DMA_PERIPH_INCREMENT           DMA_CCR_PINC
#define LL_DMA_PERIPH_NOINCREMENT         0x00000000U
#define LL_DMA_MEMORY_INCREMENT           DMA_CCR_MINC
#define LL_DMA_MEMORY_NOINCREMENT         0x00000000U
#define LL_DMA_PDATAALIGN_BYTE            0x00000000U
#define LL_DMA_PDATAALIGN_HALFWORD        DMA_CCR_PSIZE_0
#define LL_DMA_PDATAALIGN_WORD            DMA_CCR_PSIZE_1
#define LL_DMA_MDATAALIGN_BYTE            0x00000000U
#define LL_DMA_MDATAALIGN_HALFWORD        DMA_CCR_MSIZE_0
#define LL_DMA_MDATAALIGN_WORD            DMA_CCR_MSIZE_1
#define LL_DMA_PRIORITY_LOW               0x00000000U
#define LL_DMA_PRIORITY_MEDIUM            DMA_CCR_PL_0
#define LL_DMA_PRIORITY_HIGH              DMA_CCR_PL_1
#define LL_DMA_PRIORITY_VERYHIGH          (DMA_CCR_PL_0 | DMA_CCR_PL_1)

// The DMAMUX request numbers of RM0440 (the DMAMUX request table), named as the G4 LL header names them.
#define LL_DMAMUX_REQ_MEM2MEM        0x00000000U
#define LL_DMAMUX_REQ_GENERATOR0     0x00000001U
#define LL_DMAMUX_REQ_GENERATOR1     0x00000002U
#define LL_DMAMUX_REQ_GENERATOR2     0x00000003U
#define LL_DMAMUX_REQ_GENERATOR3     0x00000004U
#define LL_DMAMUX_REQ_ADC1           0x00000005U
#define LL_DMAMUX_REQ_DAC1_CH1       0x00000006U
#define LL_DMAMUX_REQ_DAC1_CH2       0x00000007U
#define LL_DMAMUX_REQ_TIM6_UP        0x00000008U
#define LL_DMAMUX_REQ_TIM7_UP        0x00000009U
#define LL_DMAMUX_REQ_SPI1_RX        0x0000000AU
#define LL_DMAMUX_REQ_SPI1_TX        0x0000000BU
#define LL_DMAMUX_REQ_SPI2_RX        0x0000000CU
#define LL_DMAMUX_REQ_SPI2_TX        0x0000000DU
#define LL_DMAMUX_REQ_SPI3_RX        0x0000000EU
#define LL_DMAMUX_REQ_SPI3_TX        0x0000000FU
#define LL_DMAMUX_REQ_I2C1_RX        0x00000010U
#define LL_DMAMUX_REQ_I2C1_TX        0x00000011U
#define LL_DMAMUX_REQ_I2C2_RX        0x00000012U
#define LL_DMAMUX_REQ_I2C2_TX        0x00000013U
#define LL_DMAMUX_REQ_I2C3_RX        0x00000014U
#define LL_DMAMUX_REQ_I2C3_TX        0x00000015U
#define LL_DMAMUX_REQ_I2C4_RX        0x00000016U
#define LL_DMAMUX_REQ_I2C4_TX        0x00000017U
#define LL_DMAMUX_REQ_USART1_RX      0x00000018U
#define LL_DMAMUX_REQ_USART1_TX      0x00000019U
#define LL_DMAMUX_REQ_USART2_RX      0x0000001AU
#define LL_DMAMUX_REQ_USART2_TX      0x0000001BU
#define LL_DMAMUX_REQ_USART3_RX      0x0000001CU
#define LL_DMAMUX_REQ_USART3_TX      0x0000001DU
#define LL_DMAMUX_REQ_UART4_RX       0x0000001EU
#define LL_DMAMUX_REQ_UART4_TX       0x0000001FU
#define LL_DMAMUX_REQ_UART5_RX       0x00000020U
#define LL_DMAMUX_REQ_UART5_TX       0x00000021U
#define LL_DMAMUX_REQ_LPUART1_RX     0x00000022U
#define LL_DMAMUX_REQ_LPUART1_TX     0x00000023U
#define LL_DMAMUX_REQ_ADC2           0x00000024U
#define LL_DMAMUX_REQ_ADC3           0x00000025U
#define LL_DMAMUX_REQ_ADC4           0x00000026U
#define LL_DMAMUX_REQ_ADC5           0x00000027U
#define LL_DMAMUX_REQ_QSPI           0x00000028U
#define LL_DMAMUX_REQ_DAC2_CH1       0x00000029U
#define LL_DMAMUX_REQ_TIM1_CH1       0x0000002AU
#define LL_DMAMUX_REQ_TIM1_CH2       0x0000002BU
#define LL_DMAMUX_REQ_TIM1_CH3       0x0000002CU
#define LL_DMAMUX_REQ_TIM1_CH4       0x0000002DU
#define LL_DMAMUX_REQ_TIM1_UP        0x0000002EU
#define LL_DMAMUX_REQ_TIM1_TRIG      0x0000002FU
#define LL_DMAMUX_REQ_TIM1_COM       0x00000030U
#define LL_DMAMUX_REQ_TIM8_CH1       0x00000031U
#define LL_DMAMUX_REQ_TIM8_CH2       0x00000032U
#define LL_DMAMUX_REQ_TIM8_CH3       0x00000033U
#define LL_DMAMUX_REQ_TIM8_CH4       0x00000034U
#define LL_DMAMUX_REQ_TIM8_UP        0x00000035U
#define LL_DMAMUX_REQ_TIM8_TRIG      0x00000036U
#define LL_DMAMUX_REQ_TIM8_COM       0x00000037U
#define LL_DMAMUX_REQ_TIM2_CH1       0x00000038U
#define LL_DMAMUX_REQ_TIM2_CH2       0x00000039U
#define LL_DMAMUX_REQ_TIM2_CH3       0x0000003AU
#define LL_DMAMUX_REQ_TIM2_CH4       0x0000003BU
#define LL_DMAMUX_REQ_TIM2_UP        0x0000003CU
#define LL_DMAMUX_REQ_TIM3_CH1       0x0000003DU
#define LL_DMAMUX_REQ_TIM3_CH2       0x0000003EU
#define LL_DMAMUX_REQ_TIM3_CH3       0x0000003FU
#define LL_DMAMUX_REQ_TIM3_CH4       0x00000040U
#define LL_DMAMUX_REQ_TIM3_UP        0x00000041U
#define LL_DMAMUX_REQ_TIM3_TRIG      0x00000042U
#define LL_DMAMUX_REQ_TIM4_CH1       0x00000043U
#define LL_DMAMUX_REQ_TIM4_CH2       0x00000044U
#define LL_DMAMUX_REQ_TIM4_CH3       0x00000045U
#define LL_DMAMUX_REQ_TIM4_CH4       0x00000046U
#define LL_DMAMUX_REQ_TIM4_UP        0x00000047U
#define LL_DMAMUX_REQ_TIM5_CH1       0x00000048U
#define LL_DMAMUX_REQ_TIM5_CH2       0x00000049U
#define LL_DMAMUX_REQ_TIM5_CH3       0x0000004AU
#define LL_DMAMUX_REQ_TIM5_CH4       0x0000004BU
#define LL_DMAMUX_REQ_TIM5_UP        0x0000004CU
#define LL_DMAMUX_REQ_TIM5_TRIG      0x0000004DU
#define LL_DMAMUX_REQ_TIM15_CH1      0x0000004EU
#define LL_DMAMUX_REQ_TIM15_UP       0x0000004FU
#define LL_DMAMUX_REQ_TIM15_TRIG     0x00000050U
#define LL_DMAMUX_REQ_TIM15_COM      0x00000051U
#define LL_DMAMUX_REQ_TIM16_CH1      0x00000052U
#define LL_DMAMUX_REQ_TIM16_UP       0x00000053U
#define LL_DMAMUX_REQ_TIM17_CH1      0x00000054U
#define LL_DMAMUX_REQ_TIM17_UP       0x00000055U
#define LL_DMAMUX_REQ_TIM20_CH1      0x00000056U
#define LL_DMAMUX_REQ_TIM20_CH2      0x00000057U
#define LL_DMAMUX_REQ_TIM20_CH3      0x00000058U
#define LL_DMAMUX_REQ_TIM20_CH4      0x00000059U
#define LL_DMAMUX_REQ_TIM20_UP       0x0000005AU
#define LL_DMAMUX_REQ_AES_IN         0x0000005BU
#define LL_DMAMUX_REQ_AES_OUT        0x0000005CU
#define LL_DMAMUX_REQ_TIM20_TRIG     0x0000005DU
#define LL_DMAMUX_REQ_TIM20_COM      0x0000005EU
#define LL_DMAMUX_REQ_HRTIM1_M       0x0000005FU
#define LL_DMAMUX_REQ_HRTIM1_A       0x00000060U
#define LL_DMAMUX_REQ_HRTIM1_B       0x00000061U
#define LL_DMAMUX_REQ_HRTIM1_C       0x00000062U
#define LL_DMAMUX_REQ_HRTIM1_D       0x00000063U
#define LL_DMAMUX_REQ_HRTIM1_E       0x00000064U
#define LL_DMAMUX_REQ_HRTIM1_F       0x00000065U
#define LL_DMAMUX_REQ_DAC3_CH1       0x00000066U
#define LL_DMAMUX_REQ_DAC3_CH2       0x00000067U
#define LL_DMAMUX_REQ_DAC4_CH1       0x00000068U
#define LL_DMAMUX_REQ_DAC4_CH2       0x00000069U
#define LL_DMAMUX_REQ_SPI4_RX        0x0000006AU
#define LL_DMAMUX_REQ_SPI4_TX        0x0000006BU
#define LL_DMAMUX_REQ_SAI1_A         0x0000006CU
#define LL_DMAMUX_REQ_SAI1_B         0x0000006DU
#define LL_DMAMUX_REQ_FMAC_READ      0x0000006EU
#define LL_DMAMUX_REQ_FMAC_WRITE     0x0000006FU
#define LL_DMAMUX_REQ_CORDIC_READ    0x00000070U
#define LL_DMAMUX_REQ_CORDIC_WRITE   0x00000071U
#define LL_DMAMUX_REQ_UCPD1_RX       0x00000072U
#define LL_DMAMUX_REQ_UCPD1_TX       0x00000073U


// The channel of a DMA instance, as the LL functions see it: 0 to 5 for the six channels of the model.
inline DMA_Channel_TypeDef &SimChannel(DMA_TypeDef *DMAx, uint32 Channel) {
	return DMAx->channels[Channel];
}


// The DMA instance of a DMA pointer: 1 for DMA1, 2 for DMA2.
inline uint32 SimInstance(DMA_TypeDef *DMAx) {
	return DMAx == DMA1 ? 1U : 2U;
}


// The flag bits of a 0-based channel in ISR: GIF, TCIF, HTIF and TEIF at 4 * channel + 0 to 3.
inline uint32 SimFlag(uint32 Channel, uint32 offset) {
	return 1U << (4U * Channel + offset);
}


inline void LL_DMA_EnableChannel(DMA_TypeDef *DMAx, uint32 Channel) {
	SimChannel(DMAx, Channel).CCR |= DMA_CCR_EN;
}


inline void LL_DMA_DisableChannel(DMA_TypeDef *DMAx, uint32 Channel) {
	SimChannel(DMAx, Channel).CCR &= ~DMA_CCR_EN;
}


inline uint32 LL_DMA_IsEnabledChannel(DMA_TypeDef *DMAx, uint32 Channel) {
	return (SimChannel(DMAx, Channel).CCR & DMA_CCR_EN) == DMA_CCR_EN ? 1U : 0U;
}


inline void LL_DMA_SetPeriphRequest(DMA_TypeDef *DMAx, uint32 Channel, uint32 PeriphRequest) {
	uint32 dmamux_ccr_offset = SimInstance(DMAx) == 2U ? 8U : 0U;
	simDmamux[Channel + dmamux_ccr_offset].CCR = (simDmamux[Channel + dmamux_ccr_offset].CCR & ~DMAMUX_CxCR_DMAREQ_ID) | PeriphRequest;
}


inline void LL_DMA_SetDataTransferDirection(DMA_TypeDef *DMAx, uint32 Channel, uint32 Direction) {
	SimChannel(DMAx, Channel).CCR = (SimChannel(DMAx, Channel).CCR & ~(DMA_CCR_DIR | DMA_CCR_MEM2MEM)) | Direction;
}


inline void LL_DMA_SetChannelPriorityLevel(DMA_TypeDef *DMAx, uint32 Channel, uint32 Priority) {
	SimChannel(DMAx, Channel).CCR = (SimChannel(DMAx, Channel).CCR & ~(DMA_CCR_PL_0 | DMA_CCR_PL_1)) | Priority;
}


inline void LL_DMA_SetMode(DMA_TypeDef *DMAx, uint32 Channel, uint32 Mode) {
	SimChannel(DMAx, Channel).CCR = (SimChannel(DMAx, Channel).CCR & ~DMA_CCR_CIRC) | Mode;
}


inline void LL_DMA_SetPeriphIncMode(DMA_TypeDef *DMAx, uint32 Channel, uint32 PeriphOrM2MSrcIncMode) {
	SimChannel(DMAx, Channel).CCR = (SimChannel(DMAx, Channel).CCR & ~DMA_CCR_PINC) | PeriphOrM2MSrcIncMode;
}


inline void LL_DMA_SetMemoryIncMode(DMA_TypeDef *DMAx, uint32 Channel, uint32 MemoryOrM2MDstIncMode) {
	SimChannel(DMAx, Channel).CCR = (SimChannel(DMAx, Channel).CCR & ~DMA_CCR_MINC) | MemoryOrM2MDstIncMode;
}


inline void LL_DMA_SetPeriphSize(DMA_TypeDef *DMAx, uint32 Channel, uint32 PeriphOrM2MSrcDataSize) {
	SimChannel(DMAx, Channel).CCR = (SimChannel(DMAx, Channel).CCR & ~(DMA_CCR_PSIZE_0 | DMA_CCR_PSIZE_1)) | PeriphOrM2MSrcDataSize;
}


inline void LL_DMA_SetMemorySize(DMA_TypeDef *DMAx, uint32 Channel, uint32 MemoryOrM2MDstDataSize) {
	SimChannel(DMAx, Channel).CCR = (SimChannel(DMAx, Channel).CCR & ~(DMA_CCR_MSIZE_0 | DMA_CCR_MSIZE_1)) | MemoryOrM2MDstDataSize;
}


inline void LL_DMA_SetMemoryAddress(DMA_TypeDef *DMAx, uint32 Channel, uint32 MemoryAddress) {
	SimChannel(DMAx, Channel).CMAR = MemoryAddress;
}


inline void LL_DMA_SetPeriphAddress(DMA_TypeDef *DMAx, uint32 Channel, uint32 PeriphAddress) {
	SimChannel(DMAx, Channel).CPAR = PeriphAddress;
}


inline void LL_DMA_SetDataLength(DMA_TypeDef *DMAx, uint32 Channel, uint32 NumberOfData) {
	SimChannel(DMAx, Channel).CNDTR = NumberOfData;
}


inline void LL_DMA_EnableIT_TC(DMA_TypeDef *DMAx, uint32 Channel) {
	SimChannel(DMAx, Channel).CCR |= DMA_CCR_TCIE;
}


inline void LL_DMA_DisableIT_TC(DMA_TypeDef *DMAx, uint32 Channel) {
	SimChannel(DMAx, Channel).CCR &= ~DMA_CCR_TCIE;
}


inline uint32 LL_DMA_IsEnabledIT_TC(DMA_TypeDef *DMAx, uint32 Channel) {
	return (SimChannel(DMAx, Channel).CCR & DMA_CCR_TCIE) == DMA_CCR_TCIE ? 1U : 0U;
}


inline void LL_DMA_EnableIT_HT(DMA_TypeDef *DMAx, uint32 Channel) {
	SimChannel(DMAx, Channel).CCR |= DMA_CCR_HTIE;
}


inline void LL_DMA_DisableIT_HT(DMA_TypeDef *DMAx, uint32 Channel) {
	SimChannel(DMAx, Channel).CCR &= ~DMA_CCR_HTIE;
}


inline uint32 LL_DMA_IsEnabledIT_HT(DMA_TypeDef *DMAx, uint32 Channel) {
	return (SimChannel(DMAx, Channel).CCR & DMA_CCR_HTIE) == DMA_CCR_HTIE ? 1U : 0U;
}


inline void LL_DMA_EnableIT_TE(DMA_TypeDef *DMAx, uint32 Channel) {
	SimChannel(DMAx, Channel).CCR |= DMA_CCR_TEIE;
}


inline void LL_DMA_DisableIT_TE(DMA_TypeDef *DMAx, uint32 Channel) {
	SimChannel(DMAx, Channel).CCR &= ~DMA_CCR_TEIE;
}


inline uint32 LL_DMA_IsEnabledIT_TE(DMA_TypeDef *DMAx, uint32 Channel) {
	return (SimChannel(DMAx, Channel).CCR & DMA_CCR_TEIE) == DMA_CCR_TEIE ? 1U : 0U;
}


// The flag reads and clears of the six channels, as the G4 LL header names them.
inline uint32 LL_DMA_IsActiveFlag_HT1(DMA_TypeDef *DMAx) { return (DMAx->ISR & SimFlag(0, 2)) != 0 ? 1U : 0U; }
inline uint32 LL_DMA_IsActiveFlag_HT2(DMA_TypeDef *DMAx) { return (DMAx->ISR & SimFlag(1, 2)) != 0 ? 1U : 0U; }
inline uint32 LL_DMA_IsActiveFlag_HT3(DMA_TypeDef *DMAx) { return (DMAx->ISR & SimFlag(2, 2)) != 0 ? 1U : 0U; }
inline uint32 LL_DMA_IsActiveFlag_HT4(DMA_TypeDef *DMAx) { return (DMAx->ISR & SimFlag(3, 2)) != 0 ? 1U : 0U; }
inline uint32 LL_DMA_IsActiveFlag_HT5(DMA_TypeDef *DMAx) { return (DMAx->ISR & SimFlag(4, 2)) != 0 ? 1U : 0U; }
inline uint32 LL_DMA_IsActiveFlag_HT6(DMA_TypeDef *DMAx) { return (DMAx->ISR & SimFlag(5, 2)) != 0 ? 1U : 0U; }
inline uint32 LL_DMA_IsActiveFlag_TC1(DMA_TypeDef *DMAx) { return (DMAx->ISR & SimFlag(0, 1)) != 0 ? 1U : 0U; }
inline uint32 LL_DMA_IsActiveFlag_TC2(DMA_TypeDef *DMAx) { return (DMAx->ISR & SimFlag(1, 1)) != 0 ? 1U : 0U; }
inline uint32 LL_DMA_IsActiveFlag_TC3(DMA_TypeDef *DMAx) { return (DMAx->ISR & SimFlag(2, 1)) != 0 ? 1U : 0U; }
inline uint32 LL_DMA_IsActiveFlag_TC4(DMA_TypeDef *DMAx) { return (DMAx->ISR & SimFlag(3, 1)) != 0 ? 1U : 0U; }
inline uint32 LL_DMA_IsActiveFlag_TC5(DMA_TypeDef *DMAx) { return (DMAx->ISR & SimFlag(4, 1)) != 0 ? 1U : 0U; }
inline uint32 LL_DMA_IsActiveFlag_TC6(DMA_TypeDef *DMAx) { return (DMAx->ISR & SimFlag(5, 1)) != 0 ? 1U : 0U; }
inline uint32 LL_DMA_IsActiveFlag_TE1(DMA_TypeDef *DMAx) { return (DMAx->ISR & SimFlag(0, 3)) != 0 ? 1U : 0U; }
inline uint32 LL_DMA_IsActiveFlag_TE2(DMA_TypeDef *DMAx) { return (DMAx->ISR & SimFlag(1, 3)) != 0 ? 1U : 0U; }
inline uint32 LL_DMA_IsActiveFlag_TE3(DMA_TypeDef *DMAx) { return (DMAx->ISR & SimFlag(2, 3)) != 0 ? 1U : 0U; }
inline uint32 LL_DMA_IsActiveFlag_TE4(DMA_TypeDef *DMAx) { return (DMAx->ISR & SimFlag(3, 3)) != 0 ? 1U : 0U; }
inline uint32 LL_DMA_IsActiveFlag_TE5(DMA_TypeDef *DMAx) { return (DMAx->ISR & SimFlag(4, 3)) != 0 ? 1U : 0U; }
inline uint32 LL_DMA_IsActiveFlag_TE6(DMA_TypeDef *DMAx) { return (DMAx->ISR & SimFlag(5, 3)) != 0 ? 1U : 0U; }

inline void LL_DMA_ClearFlag_HT1(DMA_TypeDef *DMAx) { DMAx->ISR &= ~SimFlag(0, 2); }
inline void LL_DMA_ClearFlag_HT2(DMA_TypeDef *DMAx) { DMAx->ISR &= ~SimFlag(1, 2); }
inline void LL_DMA_ClearFlag_HT3(DMA_TypeDef *DMAx) { DMAx->ISR &= ~SimFlag(2, 2); }
inline void LL_DMA_ClearFlag_HT4(DMA_TypeDef *DMAx) { DMAx->ISR &= ~SimFlag(3, 2); }
inline void LL_DMA_ClearFlag_HT5(DMA_TypeDef *DMAx) { DMAx->ISR &= ~SimFlag(4, 2); }
inline void LL_DMA_ClearFlag_HT6(DMA_TypeDef *DMAx) { DMAx->ISR &= ~SimFlag(5, 2); }
inline void LL_DMA_ClearFlag_TC1(DMA_TypeDef *DMAx) { DMAx->ISR &= ~SimFlag(0, 1); }
inline void LL_DMA_ClearFlag_TC2(DMA_TypeDef *DMAx) { DMAx->ISR &= ~SimFlag(1, 1); }
inline void LL_DMA_ClearFlag_TC3(DMA_TypeDef *DMAx) { DMAx->ISR &= ~SimFlag(2, 1); }
inline void LL_DMA_ClearFlag_TC4(DMA_TypeDef *DMAx) { DMAx->ISR &= ~SimFlag(3, 1); }
inline void LL_DMA_ClearFlag_TC5(DMA_TypeDef *DMAx) { DMAx->ISR &= ~SimFlag(4, 1); }
inline void LL_DMA_ClearFlag_TC6(DMA_TypeDef *DMAx) { DMAx->ISR &= ~SimFlag(5, 1); }
inline void LL_DMA_ClearFlag_TE1(DMA_TypeDef *DMAx) { DMAx->ISR &= ~SimFlag(0, 3); }
inline void LL_DMA_ClearFlag_TE2(DMA_TypeDef *DMAx) { DMAx->ISR &= ~SimFlag(1, 3); }
inline void LL_DMA_ClearFlag_TE3(DMA_TypeDef *DMAx) { DMAx->ISR &= ~SimFlag(2, 3); }
inline void LL_DMA_ClearFlag_TE4(DMA_TypeDef *DMAx) { DMAx->ISR &= ~SimFlag(3, 3); }
inline void LL_DMA_ClearFlag_TE5(DMA_TypeDef *DMAx) { DMAx->ISR &= ~SimFlag(4, 3); }
inline void LL_DMA_ClearFlag_TE6(DMA_TypeDef *DMAx) { DMAx->ISR &= ~SimFlag(5, 3); }

// The global flag clear of a channel (CGIFx) clears its GIF, TCIF, HTIF and TEIF bits, and no bit of another channel.
inline uint32 SimChannelFlagMask(uint32 Channel) {
	return SimFlag(Channel, 0) | SimFlag(Channel, 1) | SimFlag(Channel, 2) | SimFlag(Channel, 3);
}

inline void LL_DMA_ClearFlag_GI1(DMA_TypeDef *DMAx) { DMAx->ISR &= ~SimChannelFlagMask(0); }
inline void LL_DMA_ClearFlag_GI2(DMA_TypeDef *DMAx) { DMAx->ISR &= ~SimChannelFlagMask(1); }
inline void LL_DMA_ClearFlag_GI3(DMA_TypeDef *DMAx) { DMAx->ISR &= ~SimChannelFlagMask(2); }
inline void LL_DMA_ClearFlag_GI4(DMA_TypeDef *DMAx) { DMAx->ISR &= ~SimChannelFlagMask(3); }
inline void LL_DMA_ClearFlag_GI5(DMA_TypeDef *DMAx) { DMAx->ISR &= ~SimChannelFlagMask(4); }
inline void LL_DMA_ClearFlag_GI6(DMA_TypeDef *DMAx) { DMAx->ISR &= ~SimChannelFlagMask(5); }


// The vendor body of LL_DMA_DeInit() for one channel (stm32g4xx_ll_dma.c). The model records the call, then follows the body.
inline uint32 LL_DMA_DeInit(DMA_TypeDef *DMAx, uint32 Channel) {
	simDeInitCalls.push_back({ SimInstance(DMAx), Channel });

	if (simDeInitResult != static_cast<uint32>(SUCCESS)) {
		return simDeInitResult;
	}

	SimChannel(DMAx, Channel).CCR &= ~DMA_CCR_EN;
	SimChannel(DMAx, Channel).CCR = 0;
	SimChannel(DMAx, Channel).CNDTR = 0;
	SimChannel(DMAx, Channel).CPAR = 0;
	SimChannel(DMAx, Channel).CMAR = 0;
	LL_DMA_SetPeriphRequest(DMAx, Channel, LL_DMAMUX_REQ_MEM2MEM);

	switch (Channel) {
		case 0: LL_DMA_ClearFlag_GI1(DMAx); break;
		case 1: LL_DMA_ClearFlag_GI2(DMAx); break;
		case 2: LL_DMA_ClearFlag_GI3(DMAx); break;
		case 3: LL_DMA_ClearFlag_GI4(DMAx); break;
		case 4: LL_DMA_ClearFlag_GI5(DMAx); break;
		case 5: LL_DMA_ClearFlag_GI6(DMAx); break;
		default: break;
	}

	return static_cast<uint32>(SUCCESS);
}
