#pragma once
// Register model of the G0 DMA1 controller and of the DMAMUX request of each of its channels, for the host tests (RM0444, the DMA
// and DMAMUX sections). It has the LL functions, request names and register bits that DMAAdapterG0.h reaches, and nothing else.
// Each channel keeps its CCR, CNDTR, CPAR and CMAR, its request in DMAMUX, and its flags in ISR (GIF, TCIF, HTIF, TEIF in four
// bits per channel, as on the part). LL_DMA_DeInit with a channel resets that channel's registers, request and flags only, and
// LL_DMA_CHANNEL_ALL, which resets the whole controller, is counted, so a test sees that the adapter never calls it.
#include <vector>


// CCR bits.
#define DMA_CCR_EN          (1U << 0)
#define DMA_CCR_TCIE        (1U << 1)
#define DMA_CCR_HTIE        (1U << 2)
#define DMA_CCR_TEIE        (1U << 3)
#define DMA_CCR_DIR         (1U << 4)
#define DMA_CCR_CIRC        (1U << 5)
#define DMA_CCR_PINC        (1U << 6)
#define DMA_CCR_MINC        (1U << 7)
#define DMA_CCR_PSIZE_0     (1U << 8)
#define DMA_CCR_PSIZE_1     (1U << 9)
#define DMA_CCR_MSIZE_0     (1U << 10)
#define DMA_CCR_MSIZE_1     (1U << 11)
#define DMA_CCR_PL_0        (1U << 12)
#define DMA_CCR_PL_1        (1U << 13)
#define DMA_CCR_PL          (DMA_CCR_PL_0 | DMA_CCR_PL_1)
#define DMA_CCR_MEM2MEM     (1U << 14)


typedef enum {
	SUCCESS = 0,
	ERROR = 1
} ErrorStatus;


// The channel selectors of the LL API are 0-based: LL_DMA_CHANNEL_1 is 0.
#define LL_DMA_CHANNEL_1    0x00000000U
#define LL_DMA_CHANNEL_2    0x00000001U
#define LL_DMA_CHANNEL_3    0x00000002U
#define LL_DMA_CHANNEL_4    0x00000003U
#define LL_DMA_CHANNEL_5    0x00000004U
#define LL_DMA_CHANNEL_6    0x00000005U
#define LL_DMA_CHANNEL_7    0x00000006U
#define LL_DMA_CHANNEL_ALL  0xFFFF0000U

#define LL_DMA_DIRECTION_PERIPH_TO_MEMORY   0x00000000U
#define LL_DMA_DIRECTION_MEMORY_TO_PERIPH   DMA_CCR_DIR
#define LL_DMA_DIRECTION_MEMORY_TO_MEMORY   DMA_CCR_MEM2MEM
#define LL_DMA_MODE_NORMAL                  0x00000000U
#define LL_DMA_MODE_CIRCULAR                DMA_CCR_CIRC
#define LL_DMA_PERIPH_NOINCREMENT           0x00000000U
#define LL_DMA_PERIPH_INCREMENT             DMA_CCR_PINC
#define LL_DMA_MEMORY_INCREMENT             DMA_CCR_MINC
#define LL_DMA_PDATAALIGN_BYTE              0x00000000U
#define LL_DMA_PDATAALIGN_HALFWORD          DMA_CCR_PSIZE_0
#define LL_DMA_PDATAALIGN_WORD              DMA_CCR_PSIZE_1
#define LL_DMA_MDATAALIGN_BYTE              0x00000000U
#define LL_DMA_MDATAALIGN_HALFWORD          DMA_CCR_MSIZE_0
#define LL_DMA_MDATAALIGN_WORD              DMA_CCR_MSIZE_1
#define LL_DMA_PRIORITY_LOW                 0x00000000U
#define LL_DMA_PRIORITY_MEDIUM              DMA_CCR_PL_0
#define LL_DMA_PRIORITY_HIGH                DMA_CCR_PL_1
#define LL_DMA_PRIORITY_VERYHIGH            DMA_CCR_PL


// The DMAMUX request names that DMAAdapterG0.h names without a feature guard, with the vendor values.
#define LL_DMAMUX_REQ_MEM2MEM       0x00000000U
#define LL_DMAMUX_REQ_GENERATOR0    0x00000001U
#define LL_DMAMUX_REQ_GENERATOR1    0x00000002U
#define LL_DMAMUX_REQ_GENERATOR2    0x00000003U
#define LL_DMAMUX_REQ_GENERATOR3    0x00000004U
#define LL_DMAMUX_REQ_ADC1          0x00000005U
#define LL_DMAMUX_REQ_DAC1_CH1      0x00000008U
#define LL_DMAMUX_REQ_DAC1_CH2      0x00000009U
#define LL_DMAMUX_REQ_I2C1_RX       0x0000000AU
#define LL_DMAMUX_REQ_I2C1_TX       0x0000000BU
#define LL_DMAMUX_REQ_I2C2_RX       0x0000000CU
#define LL_DMAMUX_REQ_I2C2_TX       0x0000000DU
#define LL_DMAMUX_REQ_SPI1_RX       0x00000010U
#define LL_DMAMUX_REQ_SPI1_TX       0x00000011U
#define LL_DMAMUX_REQ_SPI2_RX       0x00000012U
#define LL_DMAMUX_REQ_SPI2_TX       0x00000013U
#define LL_DMAMUX_REQ_TIM1_CH1      0x00000014U
#define LL_DMAMUX_REQ_TIM1_CH2      0x00000015U
#define LL_DMAMUX_REQ_TIM1_CH3      0x00000016U
#define LL_DMAMUX_REQ_TIM1_CH4      0x00000017U
#define LL_DMAMUX_REQ_TIM1_TRIG_COM 0x00000018U
#define LL_DMAMUX_REQ_TIM1_UP       0x00000019U
#define LL_DMAMUX_REQ_TIM3_CH1      0x00000020U
#define LL_DMAMUX_REQ_TIM3_CH2      0x00000021U
#define LL_DMAMUX_REQ_TIM3_CH3      0x00000022U
#define LL_DMAMUX_REQ_TIM3_CH4      0x00000023U
#define LL_DMAMUX_REQ_TIM3_TRIG     0x00000024U
#define LL_DMAMUX_REQ_TIM3_UP       0x00000025U
#define LL_DMAMUX_REQ_USART1_RX     0x00000032U
#define LL_DMAMUX_REQ_USART1_TX     0x00000033U
#define LL_DMAMUX_REQ_USART2_RX     0x00000034U
#define LL_DMAMUX_REQ_USART2_TX     0x00000035U


struct DMA_TypeDef {
	uint32 ISR = 0;
	uint32 CCR[7] = {};
	uint32 CNDTR[7] = {};
	uint32 CPAR[7] = {};
	uint32 CMAR[7] = {};
};


// The DMAMUX request of each channel, by 0-based channel index.
inline uint32 simDmamuxRequest[7] = {};

// The controller of the model.
inline DMA_TypeDef simDma1;
#define DMA1 (&simDma1)


// The channel resets that LL_DMA_DeInit ran, in call order, and the enable and interrupt enables of the channel as the reset finds
// them. A call with LL_DMA_CHANNEL_ALL is counted in simControllerResets and resets nothing.
inline std::vector<uint32> simDeInitChannels;
inline uint32 simDeInitCcrAtReset = 0;
inline uint32 simControllerResets = 0;


inline uint32 SimFlagBit(uint32 channelNumber, uint32 offset) {
	return 1U << ((channelNumber - 1U) * 4U + offset);
}


inline DMA_TypeDef *SimMutable(const DMA_TypeDef *dma) {
	return const_cast<DMA_TypeDef *>(dma);
}


inline ErrorStatus LL_DMA_DeInit(DMA_TypeDef *dma, uint32 channel) {
	if (channel == LL_DMA_CHANNEL_ALL) {
		simControllerResets++;
		return SUCCESS;
	}

	simDeInitChannels.push_back(channel);
	simDeInitCcrAtReset = dma->CCR[channel];

	dma->CCR[channel] = 0;
	dma->CNDTR[channel] = 0;
	dma->CPAR[channel] = 0;
	dma->CMAR[channel] = 0;
	simDmamuxRequest[channel] = LL_DMAMUX_REQ_MEM2MEM;
	dma->ISR &= ~(0xFU << (channel * 4U));
	return SUCCESS;
}


inline void LL_DMA_EnableChannel(const DMA_TypeDef *dma, uint32 channel) { SimMutable(dma)->CCR[channel] |= DMA_CCR_EN; }
inline void LL_DMA_DisableChannel(const DMA_TypeDef *dma, uint32 channel) { SimMutable(dma)->CCR[channel] &= ~DMA_CCR_EN; }
inline uint32 LL_DMA_IsEnabledChannel(const DMA_TypeDef *dma, uint32 channel) { return (dma->CCR[channel] & DMA_CCR_EN) != 0 ? 1U : 0U; }

inline void LL_DMA_SetDataTransferDirection(const DMA_TypeDef *dma, uint32 channel, uint32 direction) {
	SimMutable(dma)->CCR[channel] = (SimMutable(dma)->CCR[channel] & ~(DMA_CCR_DIR | DMA_CCR_MEM2MEM)) | direction;
}

inline void LL_DMA_SetChannelPriorityLevel(const DMA_TypeDef *dma, uint32 channel, uint32 priority) {
	SimMutable(dma)->CCR[channel] = (SimMutable(dma)->CCR[channel] & ~DMA_CCR_PL) | priority;
}

inline void LL_DMA_SetMode(const DMA_TypeDef *dma, uint32 channel, uint32 mode) {
	SimMutable(dma)->CCR[channel] = (SimMutable(dma)->CCR[channel] & ~DMA_CCR_CIRC) | mode;
}

inline void LL_DMA_SetPeriphIncMode(const DMA_TypeDef *dma, uint32 channel, uint32 mode) {
	SimMutable(dma)->CCR[channel] = (SimMutable(dma)->CCR[channel] & ~DMA_CCR_PINC) | mode;
}

inline void LL_DMA_SetMemoryIncMode(const DMA_TypeDef *dma, uint32 channel, uint32 mode) {
	SimMutable(dma)->CCR[channel] = (SimMutable(dma)->CCR[channel] & ~DMA_CCR_MINC) | mode;
}

inline void LL_DMA_SetPeriphSize(const DMA_TypeDef *dma, uint32 channel, uint32 size) {
	SimMutable(dma)->CCR[channel] = (SimMutable(dma)->CCR[channel] & ~(DMA_CCR_PSIZE_0 | DMA_CCR_PSIZE_1)) | size;
}

inline void LL_DMA_SetMemorySize(const DMA_TypeDef *dma, uint32 channel, uint32 size) {
	SimMutable(dma)->CCR[channel] = (SimMutable(dma)->CCR[channel] & ~(DMA_CCR_MSIZE_0 | DMA_CCR_MSIZE_1)) | size;
}

inline void LL_DMA_SetDataLength(const DMA_TypeDef *dma, uint32 channel, uint32 length) { SimMutable(dma)->CNDTR[channel] = length; }
inline void LL_DMA_SetMemoryAddress(const DMA_TypeDef *dma, uint32 channel, uint32 address) { SimMutable(dma)->CMAR[channel] = address; }
inline void LL_DMA_SetPeriphAddress(const DMA_TypeDef *dma, uint32 channel, uint32 address) { SimMutable(dma)->CPAR[channel] = address; }

inline void LL_DMA_SetPeriphRequest(const DMA_TypeDef *, uint32 channel, uint32 request) { simDmamuxRequest[channel] = request; }

inline void LL_DMA_EnableIT_TC(const DMA_TypeDef *dma, uint32 channel) { SimMutable(dma)->CCR[channel] |= DMA_CCR_TCIE; }
inline void LL_DMA_DisableIT_TC(const DMA_TypeDef *dma, uint32 channel) { SimMutable(dma)->CCR[channel] &= ~DMA_CCR_TCIE; }
inline void LL_DMA_EnableIT_HT(const DMA_TypeDef *dma, uint32 channel) { SimMutable(dma)->CCR[channel] |= DMA_CCR_HTIE; }
inline void LL_DMA_DisableIT_HT(const DMA_TypeDef *dma, uint32 channel) { SimMutable(dma)->CCR[channel] &= ~DMA_CCR_HTIE; }
inline void LL_DMA_EnableIT_TE(const DMA_TypeDef *dma, uint32 channel) { SimMutable(dma)->CCR[channel] |= DMA_CCR_TEIE; }
inline void LL_DMA_DisableIT_TE(const DMA_TypeDef *dma, uint32 channel) { SimMutable(dma)->CCR[channel] &= ~DMA_CCR_TEIE; }
inline uint32 LL_DMA_IsEnabledIT_TC(const DMA_TypeDef *dma, uint32 channel) { return (dma->CCR[channel] & DMA_CCR_TCIE) != 0 ? 1U : 0U; }
inline uint32 LL_DMA_IsEnabledIT_HT(const DMA_TypeDef *dma, uint32 channel) { return (dma->CCR[channel] & DMA_CCR_HTIE) != 0 ? 1U : 0U; }
inline uint32 LL_DMA_IsEnabledIT_TE(const DMA_TypeDef *dma, uint32 channel) { return (dma->CCR[channel] & DMA_CCR_TEIE) != 0 ? 1U : 0U; }


// Flags of channels 1 to 7: the global (GIF) at offset 0, TCIF at 1, HTIF at 2 and TEIF at 3 of each channel's four bits.
inline uint32 LL_DMA_IsActiveFlag_TC1(const DMA_TypeDef *dma) { return (dma->ISR & SimFlagBit(1, 1)) != 0 ? 1U : 0U; }
inline uint32 LL_DMA_IsActiveFlag_TC2(const DMA_TypeDef *dma) { return (dma->ISR & SimFlagBit(2, 1)) != 0 ? 1U : 0U; }
inline uint32 LL_DMA_IsActiveFlag_TC3(const DMA_TypeDef *dma) { return (dma->ISR & SimFlagBit(3, 1)) != 0 ? 1U : 0U; }
inline uint32 LL_DMA_IsActiveFlag_TC4(const DMA_TypeDef *dma) { return (dma->ISR & SimFlagBit(4, 1)) != 0 ? 1U : 0U; }
inline uint32 LL_DMA_IsActiveFlag_TC5(const DMA_TypeDef *dma) { return (dma->ISR & SimFlagBit(5, 1)) != 0 ? 1U : 0U; }
inline uint32 LL_DMA_IsActiveFlag_TC6(const DMA_TypeDef *dma) { return (dma->ISR & SimFlagBit(6, 1)) != 0 ? 1U : 0U; }
inline uint32 LL_DMA_IsActiveFlag_TC7(const DMA_TypeDef *dma) { return (dma->ISR & SimFlagBit(7, 1)) != 0 ? 1U : 0U; }
inline uint32 LL_DMA_IsActiveFlag_HT1(const DMA_TypeDef *dma) { return (dma->ISR & SimFlagBit(1, 2)) != 0 ? 1U : 0U; }
inline uint32 LL_DMA_IsActiveFlag_HT2(const DMA_TypeDef *dma) { return (dma->ISR & SimFlagBit(2, 2)) != 0 ? 1U : 0U; }
inline uint32 LL_DMA_IsActiveFlag_HT3(const DMA_TypeDef *dma) { return (dma->ISR & SimFlagBit(3, 2)) != 0 ? 1U : 0U; }
inline uint32 LL_DMA_IsActiveFlag_HT4(const DMA_TypeDef *dma) { return (dma->ISR & SimFlagBit(4, 2)) != 0 ? 1U : 0U; }
inline uint32 LL_DMA_IsActiveFlag_HT5(const DMA_TypeDef *dma) { return (dma->ISR & SimFlagBit(5, 2)) != 0 ? 1U : 0U; }
inline uint32 LL_DMA_IsActiveFlag_HT6(const DMA_TypeDef *dma) { return (dma->ISR & SimFlagBit(6, 2)) != 0 ? 1U : 0U; }
inline uint32 LL_DMA_IsActiveFlag_HT7(const DMA_TypeDef *dma) { return (dma->ISR & SimFlagBit(7, 2)) != 0 ? 1U : 0U; }
inline uint32 LL_DMA_IsActiveFlag_TE1(const DMA_TypeDef *dma) { return (dma->ISR & SimFlagBit(1, 3)) != 0 ? 1U : 0U; }
inline uint32 LL_DMA_IsActiveFlag_TE2(const DMA_TypeDef *dma) { return (dma->ISR & SimFlagBit(2, 3)) != 0 ? 1U : 0U; }
inline uint32 LL_DMA_IsActiveFlag_TE3(const DMA_TypeDef *dma) { return (dma->ISR & SimFlagBit(3, 3)) != 0 ? 1U : 0U; }
inline uint32 LL_DMA_IsActiveFlag_TE4(const DMA_TypeDef *dma) { return (dma->ISR & SimFlagBit(4, 3)) != 0 ? 1U : 0U; }
inline uint32 LL_DMA_IsActiveFlag_TE5(const DMA_TypeDef *dma) { return (dma->ISR & SimFlagBit(5, 3)) != 0 ? 1U : 0U; }
inline uint32 LL_DMA_IsActiveFlag_TE6(const DMA_TypeDef *dma) { return (dma->ISR & SimFlagBit(6, 3)) != 0 ? 1U : 0U; }
inline uint32 LL_DMA_IsActiveFlag_TE7(const DMA_TypeDef *dma) { return (dma->ISR & SimFlagBit(7, 3)) != 0 ? 1U : 0U; }

inline void LL_DMA_ClearFlag_TC1(DMA_TypeDef *dma) { dma->ISR &= ~SimFlagBit(1, 1); }
inline void LL_DMA_ClearFlag_TC2(DMA_TypeDef *dma) { dma->ISR &= ~SimFlagBit(2, 1); }
inline void LL_DMA_ClearFlag_TC3(DMA_TypeDef *dma) { dma->ISR &= ~SimFlagBit(3, 1); }
inline void LL_DMA_ClearFlag_TC4(DMA_TypeDef *dma) { dma->ISR &= ~SimFlagBit(4, 1); }
inline void LL_DMA_ClearFlag_TC5(DMA_TypeDef *dma) { dma->ISR &= ~SimFlagBit(5, 1); }
inline void LL_DMA_ClearFlag_TC6(DMA_TypeDef *dma) { dma->ISR &= ~SimFlagBit(6, 1); }
inline void LL_DMA_ClearFlag_TC7(DMA_TypeDef *dma) { dma->ISR &= ~SimFlagBit(7, 1); }
inline void LL_DMA_ClearFlag_HT1(DMA_TypeDef *dma) { dma->ISR &= ~SimFlagBit(1, 2); }
inline void LL_DMA_ClearFlag_HT2(DMA_TypeDef *dma) { dma->ISR &= ~SimFlagBit(2, 2); }
inline void LL_DMA_ClearFlag_HT3(DMA_TypeDef *dma) { dma->ISR &= ~SimFlagBit(3, 2); }
inline void LL_DMA_ClearFlag_HT4(DMA_TypeDef *dma) { dma->ISR &= ~SimFlagBit(4, 2); }
inline void LL_DMA_ClearFlag_HT5(DMA_TypeDef *dma) { dma->ISR &= ~SimFlagBit(5, 2); }
inline void LL_DMA_ClearFlag_HT6(DMA_TypeDef *dma) { dma->ISR &= ~SimFlagBit(6, 2); }
inline void LL_DMA_ClearFlag_HT7(DMA_TypeDef *dma) { dma->ISR &= ~SimFlagBit(7, 2); }
inline void LL_DMA_ClearFlag_TE1(DMA_TypeDef *dma) { dma->ISR &= ~SimFlagBit(1, 3); }
inline void LL_DMA_ClearFlag_TE2(DMA_TypeDef *dma) { dma->ISR &= ~SimFlagBit(2, 3); }
inline void LL_DMA_ClearFlag_TE3(DMA_TypeDef *dma) { dma->ISR &= ~SimFlagBit(3, 3); }
inline void LL_DMA_ClearFlag_TE4(DMA_TypeDef *dma) { dma->ISR &= ~SimFlagBit(4, 3); }
inline void LL_DMA_ClearFlag_TE5(DMA_TypeDef *dma) { dma->ISR &= ~SimFlagBit(5, 3); }
inline void LL_DMA_ClearFlag_TE6(DMA_TypeDef *dma) { dma->ISR &= ~SimFlagBit(6, 3); }
inline void LL_DMA_ClearFlag_TE7(DMA_TypeDef *dma) { dma->ISR &= ~SimFlagBit(7, 3); }
