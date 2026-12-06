#pragma once
// Register model of the SPI peripheral of the STM32F1 (SPI v1, RM0008 section 25) for the host tests. It has the CMSIS bit names
// and the LL functions that SPIAdapterF1.h reaches, and nothing else. The F1 has no protocol select (LL_SPI_SetStandard) and no
// frame-format flag read (LL_SPI_IsActiveFlag_FRE), so neither is modelled here. The transmitter is always empty (TXE stays set).
// Each data write clocks one byte in: the next byte of the receive queue, or 0xEE when the queue is empty. If the receive register
// is still full, the overrun flag is raised instead, as on the device. The test drives the interrupt handler by hand, so each call
// sees the flags the model has set.
#include <System/System.h>
#include <SimTick.h>
#include <deque>
#include <vector>


// CR1 bits.
#define SPI_CR1_SPE      (1U << 6)

// CR2 interrupt enables.
#define SPI_CR2_ERRIE    (1U << 5)
#define SPI_CR2_RXNEIE   (1U << 6)
#define SPI_CR2_TXEIE    (1U << 7)

// SR status bits.
#define SPI_SR_RXNE      (1U << 0)
#define SPI_SR_TXE       (1U << 1)
#define SPI_SR_CHSIDE    (1U << 2)
#define SPI_SR_UDR       (1U << 3)
#define SPI_SR_CRCERR    (1U << 4)
#define SPI_SR_MODF      (1U << 5)
#define SPI_SR_OVR       (1U << 6)
#define SPI_SR_BSY       (1U << 7)

// The high-density and connectivity parts define SPI_I2S_SUPPORT, so the I2S block is modelled with the SPI registers.
#define SPI_I2S_SUPPORT

// I2SCFGR bits, as the CMSIS header of the high-density part names them.
#define SPI_I2SCFGR_CHLEN       (0x1U << 0)
#define SPI_I2SCFGR_DATLEN      (0x3U << 1)
#define SPI_I2SCFGR_DATLEN_0    (0x1U << 1)
#define SPI_I2SCFGR_DATLEN_1    (0x2U << 1)
#define SPI_I2SCFGR_CKPOL       (0x1U << 3)
#define SPI_I2SCFGR_I2SSTD      (0x3U << 4)
#define SPI_I2SCFGR_I2SSTD_0    (0x1U << 4)
#define SPI_I2SCFGR_I2SSTD_1    (0x2U << 4)
#define SPI_I2SCFGR_PCMSYNC     (0x1U << 7)
#define SPI_I2SCFGR_I2SCFG      (0x3U << 8)
#define SPI_I2SCFGR_I2SCFG_0    (0x1U << 8)
#define SPI_I2SCFGR_I2SCFG_1    (0x2U << 8)
#define SPI_I2SCFGR_I2SE        (0x1U << 10)
#define SPI_I2SCFGR_I2SMOD      (0x1U << 11)

// I2SPR bits.
#define SPI_I2SPR_I2SDIV        (0xFFU << 0)
#define SPI_I2SPR_ODD           (0x1U << 8)
#define SPI_I2SPR_MCKOE         (0x1U << 9)


// LL constants. The values are distinct codes; the model does not decode them.
#define LL_SPI_BAUDRATEPRESCALER_DIV2     0x00000000U
#define LL_SPI_BAUDRATEPRESCALER_DIV4     0x00000008U
#define LL_SPI_BAUDRATEPRESCALER_DIV8     0x00000010U
#define LL_SPI_BAUDRATEPRESCALER_DIV16    0x00000018U
#define LL_SPI_BAUDRATEPRESCALER_DIV32    0x00000020U
#define LL_SPI_BAUDRATEPRESCALER_DIV64    0x00000028U
#define LL_SPI_BAUDRATEPRESCALER_DIV128   0x00000030U
#define LL_SPI_BAUDRATEPRESCALER_DIV256   0x00000038U
#define LL_SPI_CRCCALCULATION_DISABLE     0x00000000U
#define LL_SPI_DATAWIDTH_8BIT             0x00000000U
#define LL_SPI_FULL_DUPLEX                0x00000000U
#define LL_SPI_HALF_DUPLEX_RX             0x00000001U
#define LL_SPI_HALF_DUPLEX_TX             0x00000002U
#define LL_SPI_LSB_FIRST                  0x00000001U
#define LL_SPI_MSB_FIRST                  0x00000000U
#define LL_SPI_MODE_MASTER                0x00000004U
#define LL_SPI_MODE_SLAVE                 0x00000000U
#define LL_SPI_NSS_SOFT                   0x00000200U
#define LL_SPI_PHASE_1EDGE                0x00000000U
#define LL_SPI_PHASE_2EDGE                0x00000001U
#define LL_SPI_POLARITY_HIGH              0x00000002U
#define LL_SPI_POLARITY_LOW               0x00000000U


typedef enum {
	SUCCESS = 0,
	ERROR = 1
} ErrorStatus;


struct SPI_TypeDef {
	uint32 CR1 = 0;
	uint32 CR2 = 0;
	uint32 SR = 0;
	uint32 DR = 0;
	uint32 I2SCFGR = 0;
	uint32 I2SPR = 0;
};


// The SPI instances the I2S block lives on. The model gives each one object, so the adapter can tell them apart by address.
inline SPI_TypeDef simSpi1;
inline SPI_TypeDef simSpi2;
inline SPI_TypeDef simSpi3;

#define SPI1 (&simSpi1)
#define SPI2 (&simSpi2)
#define SPI3 (&simSpi3)


struct LL_SPI_InitTypeDef {
	uint32 TransferDirection = 0;
	uint32 Mode = 0;
	uint32 DataWidth = 0;
	uint32 ClockPolarity = 0;
	uint32 ClockPhase = 0;
	uint32 NSS = 0;
	uint32 BaudRate = 0;
	uint32 BitOrder = 0;
	uint32 CRCCalculation = 0;
	uint32 CRCPoly = 0;
};


// Model state. The test resets it before each case.
inline std::vector<uint8> simSpiWritten;
inline std::deque<uint8> simSpiRxQueue;
inline uint8 simSpiRxData = 0;
inline uint32 simPrimask = 0;


inline void SimSpiResetModel() {
	simSpiWritten.clear();
	simSpiRxQueue.clear();
	simSpiRxData = 0;
	simPrimask = 0;
}


// The interrupt mask register of the CMSIS core, as the adapter uses it around the abort.
inline uint32 __get_PRIMASK() {
	return simPrimask;
}


inline void __set_PRIMASK(uint32 value) {
	simPrimask = value;
}


inline void __disable_irq() {
	simPrimask = 1;
}


inline void LL_SPI_ClearFlag_CRCERR(SPI_TypeDef *spi) { spi->SR &= ~SPI_SR_CRCERR; }
inline void LL_SPI_ClearFlag_OVR(SPI_TypeDef *spi) { spi->SR &= ~SPI_SR_OVR; }

// The mode fault clears SPE, as the device does.
inline void LL_SPI_ClearFlag_MODF(SPI_TypeDef *spi) {
	spi->SR &= ~SPI_SR_MODF;
	spi->CR1 &= ~SPI_CR1_SPE;
}

inline void LL_SPI_Enable(SPI_TypeDef *spi) { spi->CR1 |= SPI_CR1_SPE; }
inline void LL_SPI_Disable(SPI_TypeDef *spi) { spi->CR1 &= ~SPI_CR1_SPE; }


// The calls of LL_SPI_DeInit, in order, with the instance and its CR2 at the time of the call, so a test can see that the
// interrupt enables were off before the reset. A test sets simSpiDeInitFails to make the reset return ERROR.
struct SimSpiDeInitCall {
	const SPI_TypeDef *instance;
	uint32 cr2AtCall;
};


inline std::vector<SimSpiDeInitCall> simSpiDeInitCalls;
inline bool simSpiDeInitFails = false;


// Resets the instance to its reset values: every register is zero except the transmit buffer empty flag of SR. The vendor call
// resets only this instance's RCC bit.
inline ErrorStatus LL_SPI_DeInit(SPI_TypeDef *spi) {
	simSpiDeInitCalls.push_back({ spi, spi->CR2 });
	if (simSpiDeInitFails) {
		return ERROR;
	}

	*spi = SPI_TypeDef{};
	spi->SR = SPI_SR_TXE;
	return SUCCESS;
}
inline uint32 LL_SPI_IsEnabled(SPI_TypeDef *spi) { return (spi->CR1 & SPI_CR1_SPE) != 0; }

inline void LL_SPI_EnableIT_ERR(SPI_TypeDef *spi) { spi->CR2 |= SPI_CR2_ERRIE; }
inline void LL_SPI_EnableIT_RXNE(SPI_TypeDef *spi) { spi->CR2 |= SPI_CR2_RXNEIE; }
inline void LL_SPI_EnableIT_TXE(SPI_TypeDef *spi) { spi->CR2 |= SPI_CR2_TXEIE; }
inline void LL_SPI_DisableIT_ERR(SPI_TypeDef *spi) { spi->CR2 &= ~SPI_CR2_ERRIE; }
inline void LL_SPI_DisableIT_RXNE(SPI_TypeDef *spi) { spi->CR2 &= ~SPI_CR2_RXNEIE; }
inline void LL_SPI_DisableIT_TXE(SPI_TypeDef *spi) { spi->CR2 &= ~SPI_CR2_TXEIE; }
inline uint32 LL_SPI_IsEnabledIT_ERR(SPI_TypeDef *spi) { return (spi->CR2 & SPI_CR2_ERRIE) != 0; }
inline uint32 LL_SPI_IsEnabledIT_RXNE(SPI_TypeDef *spi) { return (spi->CR2 & SPI_CR2_RXNEIE) != 0; }
inline uint32 LL_SPI_IsEnabledIT_TXE(SPI_TypeDef *spi) { return (spi->CR2 & SPI_CR2_TXEIE) != 0; }

// A flag read advances the tick (SimTick.h), since a wait loop reads the flag on every pass.
inline uint32 LL_SPI_IsActiveFlag_BSY(SPI_TypeDef *spi) { SimStepTick(); return (spi->SR & SPI_SR_BSY) != 0; }
inline uint32 LL_SPI_IsActiveFlag_CRCERR(SPI_TypeDef *spi) { SimStepTick(); return (spi->SR & SPI_SR_CRCERR) != 0; }
inline uint32 LL_SPI_IsActiveFlag_MODF(SPI_TypeDef *spi) { SimStepTick(); return (spi->SR & SPI_SR_MODF) != 0; }
inline uint32 LL_SPI_IsActiveFlag_OVR(SPI_TypeDef *spi) { SimStepTick(); return (spi->SR & SPI_SR_OVR) != 0; }
inline uint32 LL_SPI_IsActiveFlag_RXNE(SPI_TypeDef *spi) { SimStepTick(); return (spi->SR & SPI_SR_RXNE) != 0; }
// The transmitter is always empty in the model: each write is accepted at once.
inline uint32 LL_SPI_IsActiveFlag_TXE(SPI_TypeDef *) { SimStepTick(); return 1; }

// The real LL_SPI_Init accepts only a disabled instance; an enabled one returns ERROR without changing the configuration.
inline ErrorStatus LL_SPI_Init(SPI_TypeDef *spi, LL_SPI_InitTypeDef *) {
	if (LL_SPI_IsEnabled(spi)) {
		return ERROR;
	}

	return SUCCESS;
}


// A write clocks one byte in. The byte is lost to an overrun when the receive register is still full.
inline void LL_SPI_TransmitData8(SPI_TypeDef *spi, uint8 data) {
	simSpiWritten.push_back(data);

	uint8 received = 0xEE;
	if (!simSpiRxQueue.empty()) {
		received = simSpiRxQueue.front();
		simSpiRxQueue.pop_front();
	}

	if ((spi->SR & SPI_SR_RXNE) != 0) {
		spi->SR |= SPI_SR_OVR;
	} else {
		simSpiRxData = received;
		spi->SR |= SPI_SR_RXNE;
	}
}


// A read takes the byte and empties the receive register.
inline uint8 LL_SPI_ReceiveData8(SPI_TypeDef *spi) {
	spi->SR &= ~SPI_SR_RXNE;
	return simSpiRxData;
}
