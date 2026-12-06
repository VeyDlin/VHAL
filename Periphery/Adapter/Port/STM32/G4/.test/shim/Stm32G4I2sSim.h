#pragma once
// Register model of the G4 SPI2 and SPI3 in I2S mode for the host tests of the G4 I2S adapter. It has the I2SCFGR, I2SPR and SR
// bit names and the LL functions that I2SAdapterG4.h reaches, and nothing else. The bus clock of each instance is a test switch:
// the port refuses to initialize while its clock is off. LL_I2S_DeInit() is LL_SPI_DeInit() in the vendor driver: it resets its own
// instance only and records each call in simI2sDeInitCalls. The vendor refuses an unknown instance.
#include <System/System.h>
#include <cstdint>
#include <vector>


// The device header defines this on the parts that have an I2S block. The I2S adapter is compiled only with it.
#define SPI_I2S_SUPPORT


// I2SCFGR, I2SPR, CR2 and SR bits.
#define SPI_I2SCFGR_CHLEN     (1U << 0)
#define SPI_I2SCFGR_CKPOL     (1U << 3)
#define SPI_I2SCFGR_I2SSTD    (3U << 4)
#define SPI_I2SCFGR_PCMSYNC   (1U << 7)
#define SPI_I2SCFGR_I2SCFG    (3U << 8)
#define SPI_I2SCFGR_I2SE      (1U << 10)
#define SPI_I2SCFGR_I2SMOD    (1U << 11)
#define SPI_I2SPR_ODD         (1U << 8)
#define SPI_I2SPR_MCKOE       (1U << 9)
#define SPI_CR2_ERRIE         (1U << 5)
#define SPI_CR2_RXNEIE        (1U << 6)
#define SPI_CR2_TXEIE         (1U << 7)
#define SPI_SR_RXNE           (1U << 0)
#define SPI_SR_TXE            (1U << 1)
#define SPI_SR_UDR            (1U << 3)
#define SPI_SR_OVR            (1U << 6)
#define SPI_SR_BSY            (1U << 7)
#define SPI_SR_FRE            (1U << 8)


// LL constants. The values are the register fields, as on the G4 device.
#define LL_I2S_MODE_SLAVE_TX          0x00000000U
#define LL_I2S_MODE_SLAVE_RX          0x00000100U
#define LL_I2S_MODE_MASTER_TX         0x00000200U
#define LL_I2S_MODE_MASTER_RX         0x00000300U
#define LL_I2S_STANDARD_PHILIPS       0x00000000U
#define LL_I2S_STANDARD_MSB           0x00000010U
#define LL_I2S_STANDARD_LSB           0x00000020U
#define LL_I2S_STANDARD_PCM_SHORT     0x00000030U
#define LL_I2S_STANDARD_PCM_LONG      0x000000B0U
#define LL_I2S_DATAFORMAT_16B         0x00000000U
#define LL_I2S_DATAFORMAT_16B_EXTENDED 0x00000001U
#define LL_I2S_DATAFORMAT_24B         0x00000002U
#define LL_I2S_DATAFORMAT_32B         0x00000004U
#define LL_I2S_POLARITY_LOW           0x00000000U
#define LL_I2S_POLARITY_HIGH          SPI_I2SCFGR_CKPOL
#define LL_I2S_PRESCALER_PARITY_EVEN  0x00000000U
#define LL_I2S_PRESCALER_PARITY_ODD   SPI_I2SPR_ODD


#define LL_APB1_GRP1_PERIPH_SPI2      0x00004000U
#define LL_APB1_GRP1_PERIPH_SPI3      0x00008000U


typedef enum {
	SUCCESS = 0,
	ERROR = !SUCCESS
} ErrorStatus;


typedef struct {
	uint32 CR1;
	uint32 CR2;
	uint32 SR;
	uint32 DR;
	uint32 I2SCFGR;
	uint32 I2SPR;
} SPI_TypeDef;


inline SPI_TypeDef simI2s2 = {};
inline SPI_TypeDef simI2s3 = {};
inline SPI_TypeDef simUnknownI2s = {};

#define SPI2 (&simI2s2)
#define SPI3 (&simI2s3)

// As in the device header: the instances that have an I2S block.
#define IS_I2S_ALL_INSTANCE(INSTANCE) (((INSTANCE) == SPI2) || ((INSTANCE) == SPI3))


// The data memory barrier is a core intrinsic. It has no effect on the host.
inline void __DMB(void) { }


inline bool simClockSpi2Enabled = true;
inline bool simClockSpi3Enabled = true;

// A test turns this on to make LL_I2S_DeInit() refuse a known instance. The port cannot reach the refusal with SPI2 or SPI3, so
// the switch is the only way to test the port's error branch.
inline bool simI2sDeInitFails = false;

// One call of LL_I2S_DeInit(): the instance it was given.
inline std::vector<const SPI_TypeDef *> simI2sDeInitCalls;


inline void SimI2sResetInstance(SPI_TypeDef *spi) {
	spi->CR1 = 0;
	spi->CR2 = 0;
	spi->SR = SPI_SR_TXE;
	spi->DR = 0;
	spi->I2SCFGR = 0;
	spi->I2SPR = 0x00000002U;
}


inline uint32 LL_APB1_GRP1_IsEnabledClock(uint32 periph) {
	if (periph == LL_APB1_GRP1_PERIPH_SPI2) {
		return simClockSpi2Enabled ? 1U : 0U;
	}

	if (periph == LL_APB1_GRP1_PERIPH_SPI3) {
		return simClockSpi3Enabled ? 1U : 0U;
	}

	return 0U;
}


inline ErrorStatus LL_I2S_DeInit(const SPI_TypeDef *spi) {
	if (!simI2sDeInitFails && (spi == SPI2 || spi == SPI3)) {
		SimI2sResetInstance(const_cast<SPI_TypeDef *>(spi));
		simI2sDeInitCalls.push_back(spi);
		return SUCCESS;
	}

	simI2sDeInitCalls.push_back(spi);
	return ERROR;
}


inline void LL_I2S_Enable(SPI_TypeDef *spi) { spi->I2SCFGR |= SPI_I2SCFGR_I2SE; }
inline void LL_I2S_Disable(SPI_TypeDef *spi) { spi->I2SCFGR &= ~SPI_I2SCFGR_I2SE; }
inline uint32 LL_I2S_IsEnabled(const SPI_TypeDef *spi) { return (spi->I2SCFGR & SPI_I2SCFGR_I2SE) != 0 ? 1U : 0U; }

inline void LL_I2S_EnableMasterClock(SPI_TypeDef *spi) { spi->I2SPR |= SPI_I2SPR_MCKOE; }
inline void LL_I2S_DisableMasterClock(SPI_TypeDef *spi) { spi->I2SPR &= ~SPI_I2SPR_MCKOE; }

inline void LL_I2S_SetTransferMode(SPI_TypeDef *spi, uint32 mode) {
	spi->I2SCFGR = (spi->I2SCFGR & ~SPI_I2SCFGR_I2SCFG) | mode | SPI_I2SCFGR_I2SMOD;
}

inline void LL_I2S_SetStandard(SPI_TypeDef *spi, uint32 standard) {
	spi->I2SCFGR = (spi->I2SCFGR & ~(SPI_I2SCFGR_I2SSTD | SPI_I2SCFGR_PCMSYNC)) | standard;
}

inline void LL_I2S_SetDataFormat(SPI_TypeDef *spi, uint32 format) {
	spi->I2SCFGR = (spi->I2SCFGR & ~(SPI_I2SCFGR_CHLEN | (3U << 1))) | format;
}

inline void LL_I2S_SetClockPolarity(SPI_TypeDef *spi, uint32 polarity) {
	spi->I2SCFGR = (spi->I2SCFGR & ~SPI_I2SCFGR_CKPOL) | polarity;
}

inline void LL_I2S_SetPrescalerLinear(SPI_TypeDef *spi, uint8 linear) {
	spi->I2SPR = (spi->I2SPR & ~0xFFU) | linear;
}

inline void LL_I2S_SetPrescalerParity(SPI_TypeDef *spi, uint32 parity) {
	spi->I2SPR = (spi->I2SPR & ~SPI_I2SPR_ODD) | parity;
}

inline void LL_I2S_TransmitData16(SPI_TypeDef *spi, uint16 value) { spi->DR = value; }

inline uint16 LL_I2S_ReceiveData16(SPI_TypeDef *spi) {
	spi->SR &= ~SPI_SR_RXNE;
	return static_cast<uint16>(spi->DR);
}

inline uint32 LL_I2S_IsActiveFlag_TXE(const SPI_TypeDef *spi) { return (spi->SR & SPI_SR_TXE) != 0 ? 1U : 0U; }
inline uint32 LL_I2S_IsActiveFlag_RXNE(const SPI_TypeDef *spi) { return (spi->SR & SPI_SR_RXNE) != 0 ? 1U : 0U; }
inline uint32 LL_I2S_IsActiveFlag_BSY(const SPI_TypeDef *spi) { return (spi->SR & SPI_SR_BSY) != 0 ? 1U : 0U; }
inline uint32 LL_I2S_IsActiveFlag_UDR(const SPI_TypeDef *spi) { return (spi->SR & SPI_SR_UDR) != 0 ? 1U : 0U; }
inline uint32 LL_I2S_IsActiveFlag_OVR(const SPI_TypeDef *spi) { return (spi->SR & SPI_SR_OVR) != 0 ? 1U : 0U; }
inline uint32 LL_I2S_IsActiveFlag_FRE(const SPI_TypeDef *spi) { return (spi->SR & SPI_SR_FRE) != 0 ? 1U : 0U; }

inline void LL_I2S_ClearFlag_UDR(SPI_TypeDef *spi) { spi->SR &= ~SPI_SR_UDR; }
inline void LL_I2S_ClearFlag_OVR(SPI_TypeDef *spi) { spi->SR &= ~SPI_SR_OVR; }
inline void LL_I2S_ClearFlag_FRE(SPI_TypeDef *spi) { spi->SR &= ~SPI_SR_FRE; }

inline uint32 LL_I2S_IsEnabledIT_TXE(const SPI_TypeDef *spi) { return (spi->CR2 & SPI_CR2_TXEIE) != 0 ? 1U : 0U; }
inline uint32 LL_I2S_IsEnabledIT_RXNE(const SPI_TypeDef *spi) { return (spi->CR2 & SPI_CR2_RXNEIE) != 0 ? 1U : 0U; }
inline uint32 LL_I2S_IsEnabledIT_ERR(const SPI_TypeDef *spi) { return (spi->CR2 & SPI_CR2_ERRIE) != 0 ? 1U : 0U; }

inline void LL_I2S_EnableIT_TXE(SPI_TypeDef *spi) { spi->CR2 |= SPI_CR2_TXEIE; }
inline void LL_I2S_EnableIT_RXNE(SPI_TypeDef *spi) { spi->CR2 |= SPI_CR2_RXNEIE; }
inline void LL_I2S_EnableIT_ERR(SPI_TypeDef *spi) { spi->CR2 |= SPI_CR2_ERRIE; }

inline void LL_I2S_DisableIT_TXE(SPI_TypeDef *spi) { spi->CR2 &= ~SPI_CR2_TXEIE; }
inline void LL_I2S_DisableIT_RXNE(SPI_TypeDef *spi) { spi->CR2 &= ~SPI_CR2_RXNEIE; }
inline void LL_I2S_DisableIT_ERR(SPI_TypeDef *spi) { spi->CR2 &= ~SPI_CR2_ERRIE; }
