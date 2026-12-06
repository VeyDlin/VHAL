#pragma once
// Register model of the F4 I2S block, which is the SPI block in I2S mode, for the host tests. It has the LL functions that
// I2SAdapterF4.h reaches, and nothing else, and it uses the SPI register layout from Stm32SpiSim.h. The test sets the status
// flags by hand. A flag read advances the tick (SimTick.h), so a wait loop ends after its timeout in polls. The bus clock is
// always on in the model.
#include <System/System.h>
#include <SimTick.h>
#include <Stm32F4ErrorStatusSim.h>
#include <Stm32F4SpiSim.h>


// SR bit of the I2S underrun flag. The SPI sim has no such bit.
#define SPI_SR_UDR       (1U << 3)


// CR2 bits of the I2S interrupt enables are the SPI ones.


// LL constants. The values are distinct codes; the model does not decode them.
#define LL_I2S_MODE_SLAVE_TX          0x00000000U
#define LL_I2S_MODE_SLAVE_RX          0x00000100U
#define LL_I2S_MODE_MASTER_TX         0x00000200U
#define LL_I2S_MODE_MASTER_RX         0x00000300U
#define LL_I2S_STANDARD_PHILIPS       0x00000000U
#define LL_I2S_STANDARD_MSB           0x00000010U
#define LL_I2S_STANDARD_LSB           0x00000020U
#define LL_I2S_STANDARD_PCM_SHORT     0x00000030U
#define LL_I2S_STANDARD_PCM_LONG      0x00000038U
#define LL_I2S_DATAFORMAT_16B         0x00000000U
#define LL_I2S_DATAFORMAT_16B_EXTENDED 0x00000001U
#define LL_I2S_DATAFORMAT_24B         0x00000002U
#define LL_I2S_DATAFORMAT_32B         0x00000003U
#define LL_I2S_POLARITY_LOW           0x00000000U
#define LL_I2S_POLARITY_HIGH          0x00000001U
#define LL_I2S_PRESCALER_PARITY_EVEN  0x00000000U
#define LL_I2S_PRESCALER_PARITY_ODD   0x00000001U
#define LL_APB1_GRP1_PERIPH_SPI2      0x00004000U
#define LL_APB1_GRP1_PERIPH_SPI3      0x00008000U
#define LL_APB2_GRP1_PERIPH_SPI1      0x00001000U
#define LL_APB2_GRP1_PERIPH_SPI4      0x00002000U
#define LL_APB2_GRP1_PERIPH_SPI5      0x00100000U


// The SPI instances, at their device addresses, so the adapter can tell them apart.
#define SPI1 (reinterpret_cast<SPI_TypeDef *>(0x40013000U))
// SPI2 is a real register block in the host tests, so a test can configure it and read the registers back.
inline SPI_TypeDef simSpi2Instance;
#define SPI2 (&simSpi2Instance)
#define SPI3 (reinterpret_cast<SPI_TypeDef *>(0x40003C00U))
#define SPI4 (reinterpret_cast<SPI_TypeDef *>(0x40013400U))
#define SPI5 (reinterpret_cast<SPI_TypeDef *>(0x40015000U))


inline void __DMB() { }


inline bool IS_I2S_ALL_INSTANCE(SPI_TypeDef *) {
	return true;
}


inline uint32 LL_APB1_GRP1_IsEnabledClock(uint32) {
	return 1;
}


inline uint32 LL_APB2_GRP1_IsEnabledClock(uint32) {
	return 1;
}


inline uint32 LL_I2S_IsEnabled(SPI_TypeDef *spi) {
	return (spi->CR1 & SPI_CR1_SPE) != 0;
}


inline void LL_I2S_Enable(SPI_TypeDef *spi) {
	spi->CR1 |= SPI_CR1_SPE;
}


inline void LL_I2S_Disable(SPI_TypeDef *spi) {
	spi->CR1 &= ~SPI_CR1_SPE;
}


// As in the vendor driver, the I2S block is the SPI instance: this reaches the LL_SPI_DeInit record of Stm32F4SpiSim.h.
inline ErrorStatus LL_I2S_DeInit(const SPI_TypeDef *spi) {
	return LL_SPI_DeInit(spi);
}


inline void LL_I2S_EnableMasterClock(SPI_TypeDef *) { }
inline void LL_I2S_DisableMasterClock(SPI_TypeDef *) { }
inline void LL_I2S_SetTransferMode(SPI_TypeDef *, uint32) { }
inline void LL_I2S_SetStandard(SPI_TypeDef *, uint32) { }
inline void LL_I2S_SetDataFormat(SPI_TypeDef *, uint32) { }
inline void LL_I2S_SetClockPolarity(SPI_TypeDef *, uint32) { }
inline void LL_I2S_SetPrescalerLinear(SPI_TypeDef *, uint32) { }
inline void LL_I2S_SetPrescalerParity(SPI_TypeDef *, uint32) { }


inline void LL_I2S_EnableIT_ERR(SPI_TypeDef *spi) { spi->CR2 |= SPI_CR2_ERRIE; }
inline void LL_I2S_DisableIT_ERR(SPI_TypeDef *spi) { spi->CR2 &= ~SPI_CR2_ERRIE; }
inline void LL_I2S_EnableIT_RXNE(SPI_TypeDef *spi) { spi->CR2 |= SPI_CR2_RXNEIE; }
inline void LL_I2S_DisableIT_RXNE(SPI_TypeDef *spi) { spi->CR2 &= ~SPI_CR2_RXNEIE; }
inline void LL_I2S_EnableIT_TXE(SPI_TypeDef *spi) { spi->CR2 |= SPI_CR2_TXEIE; }
inline void LL_I2S_DisableIT_TXE(SPI_TypeDef *spi) { spi->CR2 &= ~SPI_CR2_TXEIE; }
inline uint32 LL_I2S_IsEnabledIT_ERR(SPI_TypeDef *spi) { return (spi->CR2 & SPI_CR2_ERRIE) != 0; }
inline uint32 LL_I2S_IsEnabledIT_RXNE(SPI_TypeDef *spi) { return (spi->CR2 & SPI_CR2_RXNEIE) != 0; }
inline uint32 LL_I2S_IsEnabledIT_TXE(SPI_TypeDef *spi) { return (spi->CR2 & SPI_CR2_TXEIE) != 0; }


inline uint32 LL_I2S_IsActiveFlag_TXE(SPI_TypeDef *spi) {
	SimStepTick();
	return (spi->SR & SPI_SR_TXE) != 0;
}


inline uint32 LL_I2S_IsActiveFlag_RXNE(SPI_TypeDef *spi) {
	SimStepTick();
	return (spi->SR & SPI_SR_RXNE) != 0;
}


inline uint32 LL_I2S_IsActiveFlag_BSY(SPI_TypeDef *spi) {
	SimStepTick();
	return (spi->SR & SPI_SR_BSY) != 0;
}


inline uint32 LL_I2S_IsActiveFlag_OVR(SPI_TypeDef *spi) {
	SimStepTick();
	return (spi->SR & SPI_SR_OVR) != 0;
}


inline uint32 LL_I2S_IsActiveFlag_UDR(SPI_TypeDef *spi) {
	SimStepTick();
	return (spi->SR & SPI_SR_UDR) != 0;
}


inline uint32 LL_I2S_IsActiveFlag_FRE(SPI_TypeDef *spi) {
	SimStepTick();
	return (spi->SR & SPI_SR_FRE) != 0;
}


inline void LL_I2S_ClearFlag_OVR(SPI_TypeDef *spi) { spi->SR &= ~SPI_SR_OVR; }
inline void LL_I2S_ClearFlag_UDR(SPI_TypeDef *spi) { spi->SR &= ~SPI_SR_UDR; }
inline void LL_I2S_ClearFlag_FRE(SPI_TypeDef *spi) { spi->SR &= ~SPI_SR_FRE; }


inline void LL_I2S_TransmitData16(SPI_TypeDef *spi, uint16 data) {
	spi->DR = data;
}


inline uint16 LL_I2S_ReceiveData16(SPI_TypeDef *spi) {
	return static_cast<uint16>(spi->DR);
}
