#pragma once
// Register model of the G0 SPI for the host tests (RM0444, the SPI section). It has the CMSIS bit names and the LL functions with
// their vendor signatures that SPIAdapterG0.h reaches, and nothing else. A received frame is put in with SimSpiReceive(), which
// raises RXNE as the hardware does. Reading DR clears RXNE. The transmitter is always empty, so a write is accepted at once.
// LL_SPI_DeInit records the call and the CR1 the reset found, then resets only the instance it was given, as the vendor does
// through its own RCC reset bit. The clock enables of SPI1 and SPI2 are model flags, which a test can clear.
#include <System/System.h>
#include <SimTick.h>
#include <cstdint>
#include <vector>


// CR1 bits.
#define SPI_CR1_CPHA        (1U << 0)
#define SPI_CR1_CPOL        (1U << 1)
#define SPI_CR1_MSTR        (1U << 2)
#define SPI_CR1_BR          (7U << 3)
#define SPI_CR1_SPE         (1U << 6)
#define SPI_CR1_LSBFIRST    (1U << 7)
#define SPI_CR1_SSI         (1U << 8)
#define SPI_CR1_SSM         (1U << 9)
#define SPI_CR1_RXONLY      (1U << 10)
#define SPI_CR1_CRCEN       (1U << 13)
#define SPI_CR1_BIDIOE      (1U << 14)
#define SPI_CR1_BIDIMODE    (1U << 15)

// CR2 bits.
#define SPI_CR2_SSOE        (1U << 2)
#define SPI_CR2_ERRIE       (1U << 5)
#define SPI_CR2_RXNEIE      (1U << 6)
#define SPI_CR2_TXEIE       (1U << 7)
#define SPI_CR2_FRF         (1U << 4)
#define SPI_CR2_FRXTH       (1U << 12)
#define SPI_CR2_DS_16BIT    (0xFU << 8)

// SR bits.
#define SPI_SR_RXNE         (1U << 0)
#define SPI_SR_TXE          (1U << 1)
#define SPI_SR_CRCERR       (1U << 4)
#define SPI_SR_MODF         (1U << 5)
#define SPI_SR_OVR          (1U << 6)
#define SPI_SR_BSY          (1U << 7)
#define SPI_SR_FRE          (1U << 8)


// LL constants. The values are the register bits, as on the G0 device.
#define LL_SPI_DATAWIDTH_8BIT                   0x00000007U
#define LL_SPI_DATAWIDTH_16BIT                  SPI_CR2_DS_16BIT
#define LL_SPI_FULL_DUPLEX                      0x00000000U
#define LL_SPI_SIMPLEX_RX                       SPI_CR1_RXONLY
#define LL_SPI_HALF_DUPLEX_TX                   SPI_CR1_BIDIMODE
#define LL_SPI_MODE_MASTER                      SPI_CR1_MSTR
#define LL_SPI_MODE_SLAVE                       0x00000000U
#define LL_SPI_NSS_SOFT                         SPI_CR1_SSM
#define LL_SPI_BAUDRATEPRESCALER_DIV2           0x00000000U
#define LL_SPI_BAUDRATEPRESCALER_DIV4           (1U << 3)
#define LL_SPI_BAUDRATEPRESCALER_DIV8           (2U << 3)
#define LL_SPI_BAUDRATEPRESCALER_DIV16          (3U << 3)
#define LL_SPI_BAUDRATEPRESCALER_DIV32          (4U << 3)
#define LL_SPI_BAUDRATEPRESCALER_DIV64          (5U << 3)
#define LL_SPI_BAUDRATEPRESCALER_DIV128         (6U << 3)
#define LL_SPI_BAUDRATEPRESCALER_DIV256         (7U << 3)
#define LL_SPI_MSB_FIRST                        0x00000000U
#define LL_SPI_LSB_FIRST                        SPI_CR1_LSBFIRST
#define LL_SPI_PHASE_1EDGE                      0x00000000U
#define LL_SPI_PHASE_2EDGE                      SPI_CR1_CPHA
#define LL_SPI_POLARITY_LOW                     0x00000000U
#define LL_SPI_POLARITY_HIGH                    SPI_CR1_CPOL
#define LL_SPI_CRCCALCULATION_DISABLE           0x00000000U
#define LL_SPI_PROTOCOL_MOTOROLA                0x00000000U
#define LL_SPI_RX_FIFO_TH_HALF                  0x00000000U
#define LL_SPI_RX_FIFO_TH_QUARTER               SPI_CR2_FRXTH

#define LL_APB1_GRP1_PERIPH_SPI2                (1U << 14)
#define LL_APB2_GRP1_PERIPH_SPI1                (1U << 12)


typedef enum {
	SUCCESS = 0,
	ERROR = 1
} ErrorStatus;


struct SPI_TypeDef {
	uint32 CR1 = 0;
	uint32 CR2 = 0;
	uint32 SR = 0;
	uint32 DR = 0;
	uint32 I2SCFG = 0;
	uint32 I2SPR = 0;
};


struct LL_SPI_InitTypeDef {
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
};


#ifndef SET_BIT
#define SET_BIT(REG, BIT) ((REG) |= (BIT))
#endif
#ifndef CLEAR_BIT
#define CLEAR_BIT(REG, BIT) ((REG) &= ~(BIT))
#endif


// The interrupt mask register of the CMSIS core, as the adapter uses it around the abort.
inline uint32 simPrimask = 0;

inline uint32 __get_PRIMASK() {
	return simPrimask;
}

inline void __set_PRIMASK(uint32 value) {
	simPrimask = value;
}

inline void __disable_irq() {
	simPrimask = 1;
}


// Two instances, SPI1 and SPI2, so a reset can be checked to leave the other one alone.
inline SPI_TypeDef simSpi1;
inline SPI_TypeDef simSpi2;
#define SPI1 (&simSpi1)
#define SPI2 (&simSpi2)


// The clock enables of the two instances, which the adapter checks before it configures them.
inline bool simApb2Spi1Clock = true;
inline bool simApb1Spi2Clock = true;


// Each reset LL_SPI_DeInit ran, in call order, and the CR1 of the instance as the reset found it.
inline std::vector<const SPI_TypeDef *> simDeInitCalls;
inline uint32 simDeInitCr1AtReset = 0;
inline uint32 simDeInitCr2AtReset = 0;


inline SPI_TypeDef *SimMutable(const SPI_TypeDef *spi) {
	return const_cast<SPI_TypeDef *>(spi);
}


// A frame arrives: DR holds it and RXNE is raised, as the hardware does.
inline void SimSpiReceive(SPI_TypeDef *spi, uint8 data) {
	spi->DR = data;
	spi->SR |= SPI_SR_RXNE;
}


inline uint32 LL_APB2_GRP1_IsEnabledClock(uint32 periph) {
	return (periph == LL_APB2_GRP1_PERIPH_SPI1 && simApb2Spi1Clock) ? 1U : 0U;
}


inline uint32 LL_APB1_GRP1_IsEnabledClock(uint32 periph) {
	return (periph == LL_APB1_GRP1_PERIPH_SPI2 && simApb1Spi2Clock) ? 1U : 0U;
}


inline ErrorStatus LL_SPI_DeInit(const SPI_TypeDef *spi) {
	simDeInitCalls.push_back(spi);
	simDeInitCr1AtReset = spi->CR1;
	simDeInitCr2AtReset = spi->CR2;

	*SimMutable(spi) = SPI_TypeDef();
	return SUCCESS;
}


inline ErrorStatus LL_SPI_Init(SPI_TypeDef *spi, const LL_SPI_InitTypeDef *init) {
	spi->CR1 = init->Mode | init->TransferDirection | init->ClockPolarity | init->ClockPhase | init->BitOrder | init->BaudRate | init->NSS
		| (spi->CR1 & SPI_CR1_SPE);
	spi->CR2 = (spi->CR2 & ~SPI_CR2_DS_16BIT) | init->DataWidth;
	return SUCCESS;
}


inline void LL_SPI_Enable(SPI_TypeDef *spi) { spi->CR1 |= SPI_CR1_SPE; }
inline void LL_SPI_Disable(SPI_TypeDef *spi) { spi->CR1 &= ~SPI_CR1_SPE; }
inline uint32 LL_SPI_IsEnabled(const SPI_TypeDef *spi) { return (spi->CR1 & SPI_CR1_SPE) != 0 ? 1U : 0U; }

inline void LL_SPI_SetStandard(SPI_TypeDef *spi, uint32 standard) { spi->CR2 = (spi->CR2 & ~SPI_CR2_FRF) | standard; }
inline void LL_SPI_SetRxFIFOThreshold(SPI_TypeDef *spi, uint32 threshold) { spi->CR2 = (spi->CR2 & ~SPI_CR2_FRXTH) | threshold; }

inline void LL_SPI_EnableIT_TXE(const SPI_TypeDef *spi) { SimMutable(spi)->CR2 |= SPI_CR2_TXEIE; }
inline void LL_SPI_DisableIT_TXE(const SPI_TypeDef *spi) { SimMutable(spi)->CR2 &= ~SPI_CR2_TXEIE; }
inline void LL_SPI_EnableIT_RXNE(const SPI_TypeDef *spi) { SimMutable(spi)->CR2 |= SPI_CR2_RXNEIE; }
inline void LL_SPI_DisableIT_RXNE(const SPI_TypeDef *spi) { SimMutable(spi)->CR2 &= ~SPI_CR2_RXNEIE; }
inline void LL_SPI_EnableIT_ERR(const SPI_TypeDef *spi) { SimMutable(spi)->CR2 |= SPI_CR2_ERRIE; }
inline void LL_SPI_DisableIT_ERR(const SPI_TypeDef *spi) { SimMutable(spi)->CR2 &= ~SPI_CR2_ERRIE; }

inline uint32 LL_SPI_IsEnabledIT_TXE(const SPI_TypeDef *spi) { return (spi->CR2 & SPI_CR2_TXEIE) != 0 ? 1U : 0U; }
inline uint32 LL_SPI_IsEnabledIT_RXNE(const SPI_TypeDef *spi) { return (spi->CR2 & SPI_CR2_RXNEIE) != 0 ? 1U : 0U; }
inline uint32 LL_SPI_IsEnabledIT_ERR(const SPI_TypeDef *spi) { return (spi->CR2 & SPI_CR2_ERRIE) != 0 ? 1U : 0U; }

inline uint32 LL_SPI_IsActiveFlag_BSY(const SPI_TypeDef *spi) { return (spi->SR & SPI_SR_BSY) != 0 ? 1U : 0U; }
inline uint32 LL_SPI_IsActiveFlag_TXE(const SPI_TypeDef *spi) { return (spi->SR & SPI_SR_TXE) != 0 ? 1U : 0U; }
inline uint32 LL_SPI_IsActiveFlag_RXNE(const SPI_TypeDef *spi) { return (spi->SR & SPI_SR_RXNE) != 0 ? 1U : 0U; }
inline uint32 LL_SPI_IsActiveFlag_OVR(const SPI_TypeDef *spi) { return (spi->SR & SPI_SR_OVR) != 0 ? 1U : 0U; }
inline uint32 LL_SPI_IsActiveFlag_MODF(const SPI_TypeDef *spi) { return (spi->SR & SPI_SR_MODF) != 0 ? 1U : 0U; }
inline uint32 LL_SPI_IsActiveFlag_FRE(const SPI_TypeDef *spi) { return (spi->SR & SPI_SR_FRE) != 0 ? 1U : 0U; }

inline void LL_SPI_ClearFlag_OVR(SPI_TypeDef *spi) { spi->SR &= ~SPI_SR_OVR; }
inline void LL_SPI_ClearFlag_MODF(SPI_TypeDef *spi) { spi->SR &= ~SPI_SR_MODF; }
inline void LL_SPI_ClearFlag_FRE(SPI_TypeDef *spi) { spi->SR &= ~SPI_SR_FRE; }

inline uint8 LL_SPI_ReceiveData8(const SPI_TypeDef *spi) {
	SimMutable(spi)->SR &= ~SPI_SR_RXNE;
	return static_cast<uint8>(spi->DR);
}


inline uint16 LL_SPI_ReceiveData16(const SPI_TypeDef *spi) {
	SimMutable(spi)->SR &= ~SPI_SR_RXNE;
	return static_cast<uint16>(spi->DR);
}


inline void LL_SPI_TransmitData8(SPI_TypeDef *spi, uint8 data) {
	spi->DR = data;
	spi->SR |= SPI_SR_TXE;
}


inline void LL_SPI_TransmitData16(SPI_TypeDef *spi, uint16 data) {
	spi->DR = data;
	spi->SR |= SPI_SR_TXE;
}
