#pragma once
// Register model of the G0 I2S for the host tests (RM0444, the I2S section). The I2S block is the SPI block, so this model takes
// the SPI register model of shim/Stm32G0SpiSim.h and adds the I2S names that I2SAdapterG0.h reaches. The I2S configuration is
// kept in I2SCFG and I2SPR, as the reference manual has it, and the flags and interrupt enables are the SPI ones.
#include <Stm32G0SpiSim.h>


#define SPI_I2S_SUPPORT                         1
#define LL_APB1_GRP1_PERIPH_SPI3                (1U << 15)
#define IS_I2S_ALL_INSTANCE(INSTANCE)           (((INSTANCE) == SPI1) || ((INSTANCE) == SPI2) || ((INSTANCE) == SPI3))

#define SPI_SR_UDR                              (1U << 3)

#define LL_I2S_MODE_SLAVE_TX                    0x00000000U
#define LL_I2S_MODE_SLAVE_RX                    0x00000100U
#define LL_I2S_MODE_MASTER_TX                   0x00000200U
#define LL_I2S_MODE_MASTER_RX                   0x00000300U
#define LL_I2S_STANDARD_PHILIPS                 0x00000000U
#define LL_I2S_STANDARD_MSB                     0x00000010U
#define LL_I2S_STANDARD_LSB                     0x00000020U
#define LL_I2S_STANDARD_PCM_SHORT               0x00000030U
#define LL_I2S_STANDARD_PCM_LONG                0x00000040U
#define LL_I2S_DATAFORMAT_16B                   0x00000000U
#define LL_I2S_DATAFORMAT_16B_EXTENDED          0x00000001U
#define LL_I2S_DATAFORMAT_24B                   0x00000003U
#define LL_I2S_DATAFORMAT_32B                   0x00000005U
#define LL_I2S_POLARITY_LOW                     0x00000000U
#define LL_I2S_POLARITY_HIGH                    0x00000008U
#define LL_I2S_PRESCALER_PARITY_EVEN            0x00000000U
#define LL_I2S_PRESCALER_PARITY_ODD             0x00000001U


// The SPI3 instance, which the I2S adapter checks by pointer. The clock of SPI3 is not modelled, so an I2S on it is refused.
inline SPI_TypeDef simSpi3;
#define SPI3 (&simSpi3)


inline ErrorStatus LL_I2S_DeInit(const SPI_TypeDef *spi) {
	return LL_SPI_DeInit(spi);
}


inline void LL_I2S_Enable(SPI_TypeDef *spi) {
	spi->CR1 |= SPI_CR1_SPE;
	spi->SR |= SPI_SR_TXE;
}
inline void LL_I2S_Disable(SPI_TypeDef *spi) { spi->CR1 &= ~SPI_CR1_SPE; }
inline uint32 LL_I2S_IsEnabled(const SPI_TypeDef *spi) { return (spi->CR1 & SPI_CR1_SPE) != 0 ? 1U : 0U; }

inline void LL_I2S_SetTransferMode(SPI_TypeDef *spi, uint32 mode) { spi->I2SCFG = (spi->I2SCFG & ~0x00000300U) | mode; }
inline void LL_I2S_SetStandard(SPI_TypeDef *spi, uint32 standard) { spi->I2SCFG = (spi->I2SCFG & ~0x00000070U) | standard; }
inline void LL_I2S_SetDataFormat(SPI_TypeDef *spi, uint32 format) { spi->I2SCFG = (spi->I2SCFG & ~0x00000007U) | format; }
inline void LL_I2S_SetClockPolarity(SPI_TypeDef *spi, uint32 polarity) { spi->I2SCFG = (spi->I2SCFG & ~0x00000008U) | polarity; }
inline void LL_I2S_SetPrescalerLinear(SPI_TypeDef *spi, uint8 linear) { spi->I2SPR = (spi->I2SPR & ~0x000000FFU) | linear; }
inline void LL_I2S_SetPrescalerParity(SPI_TypeDef *spi, uint32 parity) { spi->I2SPR = (spi->I2SPR & ~0x00000100U) | parity; }
inline void LL_I2S_EnableMasterClock(SPI_TypeDef *spi) { spi->I2SPR |= 0x00000200U; }
inline void LL_I2S_DisableMasterClock(SPI_TypeDef *spi) { spi->I2SPR &= ~0x00000200U; }

inline void LL_I2S_EnableIT_TXE(const SPI_TypeDef *spi) { LL_SPI_EnableIT_TXE(spi); }
inline void LL_I2S_DisableIT_TXE(const SPI_TypeDef *spi) { LL_SPI_DisableIT_TXE(spi); }
inline void LL_I2S_EnableIT_RXNE(const SPI_TypeDef *spi) { LL_SPI_EnableIT_RXNE(spi); }
inline void LL_I2S_DisableIT_RXNE(const SPI_TypeDef *spi) { LL_SPI_DisableIT_RXNE(spi); }
inline void LL_I2S_EnableIT_ERR(const SPI_TypeDef *spi) { LL_SPI_EnableIT_ERR(spi); }
inline void LL_I2S_DisableIT_ERR(const SPI_TypeDef *spi) { LL_SPI_DisableIT_ERR(spi); }
inline uint32 LL_I2S_IsEnabledIT_TXE(const SPI_TypeDef *spi) { return LL_SPI_IsEnabledIT_TXE(spi); }
inline uint32 LL_I2S_IsEnabledIT_RXNE(const SPI_TypeDef *spi) { return LL_SPI_IsEnabledIT_RXNE(spi); }
inline uint32 LL_I2S_IsEnabledIT_ERR(const SPI_TypeDef *spi) { return LL_SPI_IsEnabledIT_ERR(spi); }

inline uint32 LL_I2S_IsActiveFlag_BSY(const SPI_TypeDef *spi) { return LL_SPI_IsActiveFlag_BSY(spi); }
inline uint32 LL_I2S_IsActiveFlag_TXE(const SPI_TypeDef *spi) { return LL_SPI_IsActiveFlag_TXE(spi); }
inline uint32 LL_I2S_IsActiveFlag_RXNE(const SPI_TypeDef *spi) { return LL_SPI_IsActiveFlag_RXNE(spi); }
inline uint32 LL_I2S_IsActiveFlag_OVR(const SPI_TypeDef *spi) { return LL_SPI_IsActiveFlag_OVR(spi); }
inline uint32 LL_I2S_IsActiveFlag_FRE(const SPI_TypeDef *spi) { return LL_SPI_IsActiveFlag_FRE(spi); }
inline uint32 LL_I2S_IsActiveFlag_UDR(const SPI_TypeDef *spi) { return (spi->SR & SPI_SR_UDR) != 0 ? 1U : 0U; }

inline void LL_I2S_ClearFlag_OVR(SPI_TypeDef *spi) { LL_SPI_ClearFlag_OVR(spi); }
inline void LL_I2S_ClearFlag_FRE(SPI_TypeDef *spi) { LL_SPI_ClearFlag_FRE(spi); }
inline void LL_I2S_ClearFlag_UDR(SPI_TypeDef *spi) { spi->SR &= ~SPI_SR_UDR; }

inline uint16 LL_I2S_ReceiveData16(const SPI_TypeDef *spi) { return LL_SPI_ReceiveData16(spi); }
inline void LL_I2S_TransmitData16(SPI_TypeDef *spi, uint16 data) { LL_SPI_TransmitData16(spi, data); }


// The data memory barrier of the CMSIS core, which the adapter issues around the buffer. The host has no bus to order.
inline void __DMB() { }
