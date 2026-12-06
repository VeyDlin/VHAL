#pragma once
// Register model of the G4 SPI1 and SPI2 for the host tests of the G4 SPI adapter. It has the CR1, CR2 and SR bit names and the LL
// functions that SPIAdapterG4.h reaches, and nothing else. The bus clock of each instance is a test switch in simClockEnabled:
// the port refuses to initialize while the clock is off, as the hardware does. LL_SPI_Init() refuses an enabled instance, as the
// vendor driver does. LL_SPI_DeInit() resets its own instance only and records each call in simSpiDeInitCalls. The vendor
// refuses an unknown instance and returns ERROR for it.
#include <System/System.h>
#include <cstdint>
#include <vector>


#ifndef SET_BIT
#define SET_BIT(REG, BIT) ((REG) |= (BIT))
#endif

#ifndef CLEAR_BIT
#define CLEAR_BIT(REG, BIT) ((REG) &= ~(BIT))
#endif


// CR1, CR2 and SR bits.
#define SPI_CR1_CPHA          (1U << 0)
#define SPI_CR1_CPOL          (1U << 1)
#define SPI_CR1_MSTR          (1U << 2)
#define SPI_CR1_SPE           (1U << 6)
#define SPI_CR1_LSBFIRST      (1U << 7)
#define SPI_CR1_SSI           (1U << 8)
#define SPI_CR1_SSM           (1U << 9)
#define SPI_CR1_CRCEN         (1U << 13)
#define SPI_CR2_ERRIE         (1U << 5)
#define SPI_CR2_RXNEIE        (1U << 6)
#define SPI_CR2_TXEIE         (1U << 7)
#define SPI_CR2_FRXTH         (1U << 12)
#define SPI_SR_RXNE           (1U << 0)
#define SPI_SR_TXE            (1U << 1)
#define SPI_SR_CRCERR         (1U << 4)
#define SPI_SR_MODF           (1U << 5)
#define SPI_SR_OVR            (1U << 6)
#define SPI_SR_BSY            (1U << 7)
#define SPI_SR_FRE            (1U << 8)


// LL constants. The values are the register fields, as on the G4 device.
#define LL_SPI_DATAWIDTH_8BIT          0x00000700U
#define LL_SPI_DATAWIDTH_16BIT         0x00000F00U
#define LL_SPI_FULL_DUPLEX             0x00000000U
#define LL_SPI_SIMPLEX_RX              0x00000400U
#define LL_SPI_HALF_DUPLEX_TX          0x0000C000U
#define LL_SPI_MODE_MASTER             SPI_CR1_MSTR
#define LL_SPI_MODE_SLAVE              0x00000000U
#define LL_SPI_POLARITY_LOW            0x00000000U
#define LL_SPI_POLARITY_HIGH           SPI_CR1_CPOL
#define LL_SPI_PHASE_1EDGE             0x00000000U
#define LL_SPI_PHASE_2EDGE             SPI_CR1_CPHA
#define LL_SPI_NSS_SOFT                SPI_CR1_SSM
#define LL_SPI_MSB_FIRST               0x00000000U
#define LL_SPI_LSB_FIRST               SPI_CR1_LSBFIRST
#define LL_SPI_BAUDRATEPRESCALER_DIV2   0x00000000U
#define LL_SPI_BAUDRATEPRESCALER_DIV4   0x00000008U
#define LL_SPI_BAUDRATEPRESCALER_DIV8   0x00000010U
#define LL_SPI_BAUDRATEPRESCALER_DIV16  0x00000018U
#define LL_SPI_BAUDRATEPRESCALER_DIV32  0x00000020U
#define LL_SPI_BAUDRATEPRESCALER_DIV64  0x00000028U
#define LL_SPI_BAUDRATEPRESCALER_DIV128 0x00000030U
#define LL_SPI_BAUDRATEPRESCALER_DIV256 0x00000038U
#define LL_SPI_CRCCALCULATION_DISABLE  0x00000000U
#define LL_SPI_PROTOCOL_MOTOROLA       0x00000000U
#define LL_SPI_RX_FIFO_TH_HALF         0x00000000U
#define LL_SPI_RX_FIFO_TH_QUARTER      SPI_CR2_FRXTH


#define LL_APB2_GRP1_PERIPH_SPI1       0x00001000U
#define LL_APB1_GRP1_PERIPH_SPI2       0x00004000U


typedef enum {
	SUCCESS = 0,
	ERROR = !SUCCESS
} ErrorStatus;


typedef struct {
	uint32 CR1;
	uint32 CR2;
	uint32 SR;
	uint32 DR;
} SPI_TypeDef;


typedef struct {
	uint32 TransferDirection;
	uint32 Mode;
	uint32 DataWidth;
	uint32 ClockPolarity;
	uint32 ClockPhase;
	uint32 NSS;
	uint32 BaudRate;
	uint32 BitOrder;
	uint32 CRCCalculation;
	uint32 CRCPoly;
} LL_SPI_InitTypeDef;


inline SPI_TypeDef simSpi1 = {};
inline SPI_TypeDef simSpi2 = {};
inline SPI_TypeDef simUnknownSpi = {};

#define SPI1 (&simSpi1)
#define SPI2 (&simSpi2)


// The bus clock switches of the two instances, and the last configuration LL_SPI_Init() received.
inline bool simClockSpi1Enabled = true;
inline bool simClockSpi2Enabled = true;
inline LL_SPI_InitTypeDef simLastInit = {};


// One call of LL_SPI_DeInit(): the instance it was given.
inline std::vector<const SPI_TypeDef *> simSpiDeInitCalls;


inline void SimSpiResetInstance(SPI_TypeDef *spi) {
	spi->CR1 = 0;
	spi->CR2 = 0;
	spi->SR = SPI_SR_TXE;
	spi->DR = 0;
}


inline uint32 LL_APB2_GRP1_IsEnabledClock(uint32 periph) {
	return (periph == LL_APB2_GRP1_PERIPH_SPI1 && simClockSpi1Enabled) ? 1U : 0U;
}


inline uint32 LL_APB1_GRP1_IsEnabledClock(uint32 periph) {
	return (periph == LL_APB1_GRP1_PERIPH_SPI2 && simClockSpi2Enabled) ? 1U : 0U;
}


// As in the vendor driver, an enabled instance is not configured and the call returns ERROR.
inline ErrorStatus LL_SPI_Init(SPI_TypeDef *spi, LL_SPI_InitTypeDef *init) {
	if ((spi->CR1 & SPI_CR1_SPE) != 0) {
		return ERROR;
	}

	simLastInit = *init;
	spi->CR1 = init->TransferDirection | init->Mode | init->ClockPolarity | init->ClockPhase | init->NSS | init->BaudRate | init->BitOrder
		| init->CRCCalculation;
	spi->CR2 = init->DataWidth;
	return SUCCESS;
}


// A test turns this on to make LL_SPI_DeInit() refuse a known instance. The port cannot reach the refusal with SPI1 or SPI2, so
// the switch is the only way to test the port's error branch.
inline bool simSpiDeInitFails = false;


inline ErrorStatus LL_SPI_DeInit(const SPI_TypeDef *spi) {
	if (!simSpiDeInitFails && (spi == SPI1 || spi == SPI2)) {
		SimSpiResetInstance(const_cast<SPI_TypeDef *>(spi));
		simSpiDeInitCalls.push_back(spi);
		return SUCCESS;
	}

	simSpiDeInitCalls.push_back(spi);
	return ERROR;
}


inline void LL_SPI_SetStandard(SPI_TypeDef *, uint32) { }


inline void LL_SPI_SetRxFIFOThreshold(SPI_TypeDef *spi, uint32 threshold) {
	spi->CR2 = (spi->CR2 & ~SPI_CR2_FRXTH) | threshold;
}


inline void LL_SPI_Enable(SPI_TypeDef *spi) {
	spi->CR1 |= SPI_CR1_SPE;
}


inline void LL_SPI_Disable(SPI_TypeDef *spi) {
	spi->CR1 &= ~SPI_CR1_SPE;
}


inline uint32 LL_SPI_IsEnabled(const SPI_TypeDef *spi) {
	return (spi->CR1 & SPI_CR1_SPE) != 0 ? 1U : 0U;
}


inline void LL_SPI_TransmitData8(SPI_TypeDef *spi, uint8 value) {
	spi->DR = value;
}


inline void LL_SPI_TransmitData16(SPI_TypeDef *spi, uint16 value) {
	spi->DR = value;
}


inline uint8 LL_SPI_ReceiveData8(SPI_TypeDef *spi) {
	spi->SR &= ~SPI_SR_RXNE;
	return static_cast<uint8>(spi->DR);
}


inline uint16 LL_SPI_ReceiveData16(SPI_TypeDef *spi) {
	spi->SR &= ~SPI_SR_RXNE;
	return static_cast<uint16>(spi->DR);
}


inline uint32 LL_SPI_IsActiveFlag_TXE(const SPI_TypeDef *spi) { return (spi->SR & SPI_SR_TXE) != 0 ? 1U : 0U; }
inline uint32 LL_SPI_IsActiveFlag_RXNE(const SPI_TypeDef *spi) { return (spi->SR & SPI_SR_RXNE) != 0 ? 1U : 0U; }
inline uint32 LL_SPI_IsActiveFlag_BSY(const SPI_TypeDef *spi) { return (spi->SR & SPI_SR_BSY) != 0 ? 1U : 0U; }
inline uint32 LL_SPI_IsActiveFlag_OVR(const SPI_TypeDef *spi) { return (spi->SR & SPI_SR_OVR) != 0 ? 1U : 0U; }
inline uint32 LL_SPI_IsActiveFlag_MODF(const SPI_TypeDef *spi) { return (spi->SR & SPI_SR_MODF) != 0 ? 1U : 0U; }
inline uint32 LL_SPI_IsActiveFlag_FRE(const SPI_TypeDef *spi) { return (spi->SR & SPI_SR_FRE) != 0 ? 1U : 0U; }

inline void LL_SPI_ClearFlag_OVR(SPI_TypeDef *spi) { spi->SR &= ~SPI_SR_OVR; }
inline void LL_SPI_ClearFlag_FRE(SPI_TypeDef *spi) { spi->SR &= ~SPI_SR_FRE; }
inline void LL_SPI_ClearFlag_MODF(SPI_TypeDef *spi) { spi->SR &= ~SPI_SR_MODF; }

inline uint32 LL_SPI_IsEnabledIT_TXE(const SPI_TypeDef *spi) { return (spi->CR2 & SPI_CR2_TXEIE) != 0 ? 1U : 0U; }
inline uint32 LL_SPI_IsEnabledIT_RXNE(const SPI_TypeDef *spi) { return (spi->CR2 & SPI_CR2_RXNEIE) != 0 ? 1U : 0U; }
inline uint32 LL_SPI_IsEnabledIT_ERR(const SPI_TypeDef *spi) { return (spi->CR2 & SPI_CR2_ERRIE) != 0 ? 1U : 0U; }

inline void LL_SPI_EnableIT_TXE(SPI_TypeDef *spi) { spi->CR2 |= SPI_CR2_TXEIE; }
inline void LL_SPI_EnableIT_RXNE(SPI_TypeDef *spi) { spi->CR2 |= SPI_CR2_RXNEIE; }
inline void LL_SPI_EnableIT_ERR(SPI_TypeDef *spi) { spi->CR2 |= SPI_CR2_ERRIE; }

inline void LL_SPI_DisableIT_TXE(SPI_TypeDef *spi) { spi->CR2 &= ~SPI_CR2_TXEIE; }
inline void LL_SPI_DisableIT_RXNE(SPI_TypeDef *spi) { spi->CR2 &= ~SPI_CR2_RXNEIE; }
inline void LL_SPI_DisableIT_ERR(SPI_TypeDef *spi) { spi->CR2 &= ~SPI_CR2_ERRIE; }


// The interrupt mask and the primask are not modelled on the host: the critical section is empty.
inline uint32 __get_PRIMASK(void) { return 0; }
inline void __disable_irq(void) { }
inline void __set_PRIMASK(uint32) { }
