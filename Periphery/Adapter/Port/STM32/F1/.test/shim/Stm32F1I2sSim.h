#pragma once
// Register model of the I2S block of the STM32F1 (the SPI block in I2S mode, RM0008 section 25) for the host tests. It has the
// LL functions that I2SAdapterF1.h reaches, with the bodies of the vendor header (stm32f1xx_ll_spi.h) on the SPI registers of
// Stm32F1SpiSim.h, so the tests can read the I2SCFGR and I2SPR words the adapter wrote. The status flags are set by the test,
// and a flag read advances the tick (SimTick.h), so a wait loop ends after its timeout. Each 16-bit data write is recorded in
// simI2sWritten, in the order of the writes.
#include <Stm32F1SpiSim.h>


// LL constants. The values are those of the vendor header.
#define LL_I2S_MODE_SLAVE_TX               0x00000000U
#define LL_I2S_MODE_SLAVE_RX               (SPI_I2SCFGR_I2SCFG_0)
#define LL_I2S_MODE_MASTER_TX              (SPI_I2SCFGR_I2SCFG_1)
#define LL_I2S_MODE_MASTER_RX              (SPI_I2SCFGR_I2SCFG_0 | SPI_I2SCFGR_I2SCFG_1)
#define LL_I2S_STANDARD_PHILIPS            0x00000000U
#define LL_I2S_STANDARD_MSB                (SPI_I2SCFGR_I2SSTD_0)
#define LL_I2S_STANDARD_LSB                (SPI_I2SCFGR_I2SSTD_1)
#define LL_I2S_STANDARD_PCM_SHORT          (SPI_I2SCFGR_I2SSTD_0 | SPI_I2SCFGR_I2SSTD_1)
#define LL_I2S_STANDARD_PCM_LONG           (SPI_I2SCFGR_I2SSTD_0 | SPI_I2SCFGR_I2SSTD_1 | SPI_I2SCFGR_PCMSYNC)
#define LL_I2S_DATAFORMAT_16B              0x00000000U
#define LL_I2S_DATAFORMAT_16B_EXTENDED     (SPI_I2SCFGR_CHLEN)
#define LL_I2S_DATAFORMAT_24B              (SPI_I2SCFGR_CHLEN | SPI_I2SCFGR_DATLEN_0)
#define LL_I2S_DATAFORMAT_32B              (SPI_I2SCFGR_CHLEN | SPI_I2SCFGR_DATLEN_1)
#define LL_I2S_POLARITY_LOW                0x00000000U
#define LL_I2S_POLARITY_HIGH               (SPI_I2SCFGR_CKPOL)
#define LL_I2S_PRESCALER_PARITY_EVEN       0x00000000U
#define LL_I2S_PRESCALER_PARITY_ODD        (SPI_I2SPR_ODD >> 8U)
#define LL_I2S_MCLK_OUTPUT_DISABLE         0x00000000U
#define LL_I2S_MCLK_OUTPUT_ENABLE          (SPI_I2SPR_MCKOE)


// The bus check of the vendor header. The model's bus clock is always on.
#define IS_I2S_ALL_INSTANCE(INSTANCE)      (((INSTANCE) == SPI2) || ((INSTANCE) == SPI3))


// The write barrier of the CMSIS core. The model has no pipeline.
inline void __DMB() { }


// Every 16-bit data write, in order.
inline std::vector<uint16> simI2sWritten;


inline void SimI2sResetModel() {
	simI2sWritten.clear();
}


inline void LL_I2S_Enable(SPI_TypeDef *spi) { spi->I2SCFGR |= (SPI_I2SCFGR_I2SMOD | SPI_I2SCFGR_I2SE); }
inline void LL_I2S_Disable(SPI_TypeDef *spi) { spi->I2SCFGR &= ~(SPI_I2SCFGR_I2SMOD | SPI_I2SCFGR_I2SE); }


// The vendor LL_I2S_DeInit resets the SPI block the I2S runs on, through LL_SPI_DeInit, so the reset is recorded there.
inline ErrorStatus LL_I2S_DeInit(SPI_TypeDef *spi) {
	return LL_SPI_DeInit(spi);
}

inline uint32 LL_I2S_IsEnabled(SPI_TypeDef *spi) { return (spi->I2SCFGR & SPI_I2SCFGR_I2SE) == SPI_I2SCFGR_I2SE ? 1U : 0U; }

inline void LL_I2S_SetDataFormat(SPI_TypeDef *spi, uint32 dataFormat) {
	spi->I2SCFGR = (spi->I2SCFGR & ~(SPI_I2SCFGR_DATLEN | SPI_I2SCFGR_CHLEN)) | dataFormat;
}

inline void LL_I2S_SetClockPolarity(SPI_TypeDef *spi, uint32 clockPolarity) { spi->I2SCFGR |= clockPolarity; }

inline void LL_I2S_SetStandard(SPI_TypeDef *spi, uint32 standard) {
	spi->I2SCFGR = (spi->I2SCFGR & ~(SPI_I2SCFGR_I2SSTD | SPI_I2SCFGR_PCMSYNC)) | standard;
}

inline void LL_I2S_SetTransferMode(SPI_TypeDef *spi, uint32 mode) {
	spi->I2SCFGR = (spi->I2SCFGR & ~SPI_I2SCFGR_I2SCFG) | mode;
}

inline void LL_I2S_SetPrescalerLinear(SPI_TypeDef *spi, uint8 prescalerLinear) {
	spi->I2SPR = (spi->I2SPR & ~SPI_I2SPR_I2SDIV) | prescalerLinear;
}

inline void LL_I2S_SetPrescalerParity(SPI_TypeDef *spi, uint32 prescalerParity) {
	spi->I2SPR = (spi->I2SPR & ~SPI_I2SPR_ODD) | (prescalerParity << 8U);
}

inline void LL_I2S_EnableMasterClock(SPI_TypeDef *spi) { spi->I2SPR |= SPI_I2SPR_MCKOE; }
inline void LL_I2S_DisableMasterClock(SPI_TypeDef *spi) { spi->I2SPR &= ~SPI_I2SPR_MCKOE; }

inline uint32 LL_I2S_IsActiveFlag_TXE(SPI_TypeDef *spi) { SimStepTick(); return (spi->SR & SPI_SR_TXE) != 0; }
inline uint32 LL_I2S_IsActiveFlag_RXNE(SPI_TypeDef *spi) { SimStepTick(); return (spi->SR & SPI_SR_RXNE) != 0; }
inline uint32 LL_I2S_IsActiveFlag_BSY(SPI_TypeDef *spi) { SimStepTick(); return (spi->SR & SPI_SR_BSY) != 0; }
inline uint32 LL_I2S_IsActiveFlag_OVR(SPI_TypeDef *spi) { SimStepTick(); return (spi->SR & SPI_SR_OVR) != 0; }
inline uint32 LL_I2S_IsActiveFlag_UDR(SPI_TypeDef *spi) { SimStepTick(); return (spi->SR & SPI_SR_UDR) != 0; }

inline void LL_I2S_ClearFlag_OVR(SPI_TypeDef *spi) { spi->SR &= ~SPI_SR_OVR; }

// The underrun flag is cleared by a read of SR, as on the device.
inline void LL_I2S_ClearFlag_UDR(SPI_TypeDef *spi) {
	uint32 status = spi->SR;
	(void)status;
}

inline void LL_I2S_EnableIT_ERR(SPI_TypeDef *spi) { spi->CR2 |= SPI_CR2_ERRIE; }
inline void LL_I2S_EnableIT_RXNE(SPI_TypeDef *spi) { spi->CR2 |= SPI_CR2_RXNEIE; }
inline void LL_I2S_EnableIT_TXE(SPI_TypeDef *spi) { spi->CR2 |= SPI_CR2_TXEIE; }
inline void LL_I2S_DisableIT_ERR(SPI_TypeDef *spi) { spi->CR2 &= ~SPI_CR2_ERRIE; }
inline void LL_I2S_DisableIT_RXNE(SPI_TypeDef *spi) { spi->CR2 &= ~SPI_CR2_RXNEIE; }
inline void LL_I2S_DisableIT_TXE(SPI_TypeDef *spi) { spi->CR2 &= ~SPI_CR2_TXEIE; }
inline uint32 LL_I2S_IsEnabledIT_ERR(SPI_TypeDef *spi) { return (spi->CR2 & SPI_CR2_ERRIE) != 0; }
inline uint32 LL_I2S_IsEnabledIT_RXNE(SPI_TypeDef *spi) { return (spi->CR2 & SPI_CR2_RXNEIE) != 0; }
inline uint32 LL_I2S_IsEnabledIT_TXE(SPI_TypeDef *spi) { return (spi->CR2 & SPI_CR2_TXEIE) != 0; }

// A write records the word and leaves it in DR. A read takes it and empties the receive register.
inline void LL_I2S_TransmitData16(SPI_TypeDef *spi, uint16 txData) {
	spi->DR = txData;
	simI2sWritten.push_back(txData);
}

inline uint16 LL_I2S_ReceiveData16(SPI_TypeDef *spi) {
	spi->SR &= ~SPI_SR_RXNE;
	return static_cast<uint16>(spi->DR);
}
