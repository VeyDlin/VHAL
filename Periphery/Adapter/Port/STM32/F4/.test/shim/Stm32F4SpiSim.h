#pragma once
// Register model of the F4 SPI peripheral for the host tests. It has the CMSIS bit names and the LL functions that
// SPIAdapterF4.h and the shared SPI base reach, and nothing else. The transmitter is always empty (TXE stays set). Each data
// write clocks one byte in: the next byte of the receive queue, or 0xEE when the queue is empty. If the receive register is
// still full, the overrun flag is raised instead, as on the device. The test drives the interrupt handler by hand, so each
// call sees the flags the model has set.
#include <System/System.h>
#include <SimTick.h>
#include <Stm32F4DmaSim.h>
#include <Stm32F4ErrorStatusSim.h>
#include <cstdint>
#include <deque>
#include <vector>


// CR1 bits.
#define SPI_CR1_SPE      (1U << 6)

// CR2 interrupt enables.
#define SPI_CR2_ERRIE    (1U << 5)
#define SPI_CR2_RXNEIE   (1U << 6)
#define SPI_CR2_TXEIE    (1U << 7)

// CR2 DMA request enables. A stream of the SPI is served only while its enable is set.
#define SPI_CR2_RXDMAEN  (1U << 0)
#define SPI_CR2_TXDMAEN  (1U << 1)

// SR status bits.
#define SPI_SR_RXNE      (1U << 0)
#define SPI_SR_TXE       (1U << 1)
#define SPI_SR_CRCERR    (1U << 4)
#define SPI_SR_MODF      (1U << 5)
#define SPI_SR_OVR       (1U << 6)
#define SPI_SR_BSY       (1U << 7)
#define SPI_SR_FRE       (1U << 8)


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
#define LL_SPI_PROTOCOL_MOTOROLA          0x00000000U



struct SPI_TypeDef {
	uint32 CR1 = 0;
	uint32 CR2 = 0;
	uint32 SR = 0;
	uint32 DR = 0;
};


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

// Stuck flags: a set knob holds the flag clear, as a periphery that never sets it does. The timeout tests set them.
inline bool simSpiRxneStuck = false;
inline bool simSpiTxeStuck = false;

// A stuck DMA: a set knob keeps the transfer from running, so its streams never complete.
inline bool simSpiDmaStuck = false;

// The buffers the DMA may move bytes from or to. A stream holds only the low 32 bits of an address, so a test registers each buffer.
inline std::vector<uint8*> simDmaBuffers;


inline void SimSpiResetModel() {
	simSpiWritten.clear();
	simSpiRxQueue.clear();
	simSpiRxData = 0;
	simPrimask = 0;
	simSpiRxneStuck = false;
	simSpiTxeStuck = false;
	simSpiDmaStuck = false;
	simDmaBuffers.clear();
	simDmaOrderLog.clear();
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
inline void LL_SPI_ClearFlag_FRE(SPI_TypeDef *spi) { spi->SR &= ~SPI_SR_FRE; }
inline void LL_SPI_ClearFlag_OVR(SPI_TypeDef *spi) { spi->SR &= ~SPI_SR_OVR; }

// The mode fault clears SPE, as the device does.
inline void LL_SPI_ClearFlag_MODF(SPI_TypeDef *spi) {
	spi->SR &= ~SPI_SR_MODF;
	spi->CR1 &= ~SPI_CR1_SPE;
}

inline void LL_SPI_Enable(SPI_TypeDef *spi) { spi->CR1 |= SPI_CR1_SPE; }
inline void LL_SPI_Disable(SPI_TypeDef *spi) { spi->CR1 &= ~SPI_CR1_SPE; }


// The instances that LL_SPI_DeInit reset, in call order. A test sets simSpiDeInitFails to make the reset return ERROR.
inline std::vector<const SPI_TypeDef*> simSpiDeInitCalls;
inline bool simSpiDeInitFails = false;


// Resets the instance to its reset values, which are zero in this model. The vendor call resets only this instance's RCC bit.
inline ErrorStatus LL_SPI_DeInit(const SPI_TypeDef *spi) {
	simSpiDeInitCalls.push_back(spi);
	if (simSpiDeInitFails) {
		return ERROR;
	}

	*const_cast<SPI_TypeDef*>(spi) = SPI_TypeDef{};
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
inline uint32 LL_SPI_IsActiveFlag_FRE(SPI_TypeDef *spi) { SimStepTick(); return (spi->SR & SPI_SR_FRE) != 0; }
inline uint32 LL_SPI_IsActiveFlag_MODF(SPI_TypeDef *spi) { SimStepTick(); return (spi->SR & SPI_SR_MODF) != 0; }
inline uint32 LL_SPI_IsActiveFlag_OVR(SPI_TypeDef *spi) { SimStepTick(); return (spi->SR & SPI_SR_OVR) != 0; }
inline uint32 LL_SPI_IsActiveFlag_RXNE(SPI_TypeDef *spi) { SimStepTick(); return !simSpiRxneStuck && (spi->SR & SPI_SR_RXNE) != 0; }
// The transmitter is always empty in the model unless it is stuck: each write is accepted at once.
inline uint32 LL_SPI_IsActiveFlag_TXE(SPI_TypeDef *) { SimStepTick(); return !simSpiTxeStuck; }

// The real LL_SPI_Init accepts only a disabled instance; an enabled one returns ERROR without changing the configuration.
inline ErrorStatus LL_SPI_Init(SPI_TypeDef *spi, LL_SPI_InitTypeDef *) {
	if (LL_SPI_IsEnabled(spi)) {
		return ERROR;
	}

	return SUCCESS;
}

inline void LL_SPI_SetStandard(SPI_TypeDef *, uint32) { }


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



// The address a stream holds for a buffer or register: its low 32 bits, as the adapter writes it.
inline uint32 SimDmaAddress(const void *address) {
	return static_cast<uint32>(reinterpret_cast<uintptr_t>(address));
}


// The address of the data register, as the LL call of the device gives it.
inline uint32 LL_SPI_DMA_GetRegAddr(const SPI_TypeDef *spi) {
	return SimDmaAddress(&spi->DR);
}


inline void SimDmaRegisterBuffer(const void *buffer) {
	simDmaBuffers.push_back(const_cast<uint8*>(static_cast<const uint8*>(buffer)));
}


inline uint8 *SimDmaBufferAt(uint32 address) {
	for (uint8 *buffer : simDmaBuffers) {
		if (SimDmaAddress(buffer) == address) {
			return buffer;
		}
	}

	return nullptr;
}


// The enabled stream of a controller whose data register is the address and whose direction is the given one.
inline bool SimFindEnabledStream(uint32 direction, uint32 address, DMA_TypeDef *&controller, uint32 &stream) {
	DMA_TypeDef *controllers[2] = { &simDma1, &simDma2 };
	for (DMA_TypeDef *candidate : controllers) {
		for (uint32 index = 0; index < 8; index++) {
			if (!SimDmaStreamEnabled(candidate, index) || candidate->PAR[index] != address) {
				continue;
			}

			if ((candidate->CR[index] & DMA_SxCR_DIR) != direction) {
				continue;
			}

			controller = candidate;
			stream = index;
			return true;
		}
	}

	return false;
}


// Runs a full-duplex transfer once both SPI request enables are set and a receive and a transmit stream are enabled on the data
// register. Each byte is clocked out of the transmit buffer and the byte it receives is written to the receive buffer, then both
// streams stop with their transfer-complete flags set. A stuck knob leaves the transfer undone.
inline void SimSpiDmaRunIfArmed(SPI_TypeDef *spi) {
	if ((spi->CR2 & (SPI_CR2_RXDMAEN | SPI_CR2_TXDMAEN)) != (SPI_CR2_RXDMAEN | SPI_CR2_TXDMAEN) || simSpiDmaStuck) {
		return;
	}

	uint32 dataAddress = SimDmaAddress(&spi->DR);
	DMA_TypeDef *receiveController = nullptr;
	DMA_TypeDef *transmitController = nullptr;
	uint32 receiveStream = 0;
	uint32 transmitStream = 0;
	if (!SimFindEnabledStream(LL_DMA_DIRECTION_PERIPH_TO_MEMORY, dataAddress, receiveController, receiveStream)) {
		return;
	}

	if (!SimFindEnabledStream(LL_DMA_DIRECTION_MEMORY_TO_PERIPH, dataAddress, transmitController, transmitStream)) {
		return;
	}

	uint32 count = receiveController->NDTR[receiveStream];
	if (transmitController->NDTR[transmitStream] != count) {
		System::Abort("the DMA streams of an SPI transfer count different items", __FILE__, __LINE__);
	}

	uint8 *source = SimDmaBufferAt(transmitController->M0AR[transmitStream]);
	uint8 *destination = SimDmaBufferAt(receiveController->M0AR[receiveStream]);
	if (source == nullptr || destination == nullptr) {
		System::Abort("the DMA of an SPI transfer uses a buffer that the test did not register", __FILE__, __LINE__);
	}

	for (uint32 index = 0; index < count; index++) {
		LL_SPI_TransmitData8(spi, source[index]);
		destination[index] = LL_SPI_ReceiveData8(spi);
	}

	receiveController->NDTR[receiveStream] = 0;
	transmitController->NDTR[transmitStream] = 0;
	receiveController->CR[receiveStream] &= ~DMA_SxCR_EN;
	transmitController->CR[transmitStream] &= ~DMA_SxCR_EN;
	SimDmaRaiseTransferComplete(receiveController, receiveStream);
	SimDmaRaiseTransferComplete(transmitController, transmitStream);
}


// The request enables of the DMA. Each one is logged in order, and setting one runs a transfer if the other one and both streams are ready.
inline void LL_SPI_EnableDMAReq_RX(SPI_TypeDef *spi) {
	spi->CR2 |= SPI_CR2_RXDMAEN;
	simDmaOrderLog.push_back("SPI RX DMA request");
	SimSpiDmaRunIfArmed(spi);
}


inline void LL_SPI_EnableDMAReq_TX(SPI_TypeDef *spi) {
	spi->CR2 |= SPI_CR2_TXDMAEN;
	simDmaOrderLog.push_back("SPI TX DMA request");
	SimSpiDmaRunIfArmed(spi);
}


inline void LL_SPI_DisableDMAReq_RX(SPI_TypeDef *spi) { spi->CR2 &= ~SPI_CR2_RXDMAEN; }
inline void LL_SPI_DisableDMAReq_TX(SPI_TypeDef *spi) { spi->CR2 &= ~SPI_CR2_TXDMAEN; }
inline uint32 LL_SPI_IsEnabledDMAReq_RX(SPI_TypeDef *spi) { return (spi->CR2 & SPI_CR2_RXDMAEN) != 0; }
inline uint32 LL_SPI_IsEnabledDMAReq_TX(SPI_TypeDef *spi) { return (spi->CR2 & SPI_CR2_TXDMAEN) != 0; }
