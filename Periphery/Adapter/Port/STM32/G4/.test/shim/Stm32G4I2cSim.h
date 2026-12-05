#pragma once
// Register model of the I2C v2 peripheral (STM32G0 and STM32G4) for the host tests. It has the CMSIS bit names and the LL functions
// that I2CV2.h and the family files reach, and nothing else. The test drives the bus by hand: it sets the interrupt status bits in
// ISR before each interrupt, and it reads back what the adapter wrote to TXDR, CR2 and OAR1. ICR is write-one-to-clear, as on the
// part, so a test sees every flag the adapter cleared. The clock is the same as the F4 model's: SimStepTick runs on each ISR read.
#include <System/System.h>
#include <SimTick.h>
#include <deque>
#include <vector>


// CR1 bits.
#define I2C_CR1_PE         (1U << 0)
#define I2C_CR1_TXIE       (1U << 1)
#define I2C_CR1_RXIE       (1U << 2)
#define I2C_CR1_ADDRIE     (1U << 3)
#define I2C_CR1_NACKIE     (1U << 4)
#define I2C_CR1_STOPIE     (1U << 5)
#define I2C_CR1_TCIE       (1U << 6)
#define I2C_CR1_ERRIE      (1U << 7)
#define I2C_CR1_ANFOFF     (1U << 12)
#define I2C_CR1_NOSTRETCH  (1U << 17)
#define I2C_CR1_GCEN       (1U << 19)

// CR2 bits and fields.
#define I2C_CR2_SADD_Msk   (0x3FFU)
#define I2C_CR2_RD_WRN     (1U << 10)
#define I2C_CR2_START      (1U << 13)
#define I2C_CR2_STOP       (1U << 14)
#define I2C_CR2_NACK       (1U << 15)
#define I2C_CR2_NBYTES_Pos 16U
#define I2C_CR2_NBYTES_Msk (0xFFU << 16)
#define I2C_CR2_RELOAD     (1U << 24)
#define I2C_CR2_AUTOEND    (1U << 25)

// OAR1 and OAR2 bits.
#define I2C_OAR1_OA1       (0x3FFU)
#define I2C_OAR1_OA1MODE   (1U << 10)
#define I2C_OAR1_OA1EN     (1U << 15)
#define I2C_OAR2_OA2EN     (1U << 15)

// ISR bits.
#define I2C_ISR_TXE       (1U << 0)
#define I2C_ISR_TXIS      (1U << 1)
#define I2C_ISR_RXNE      (1U << 2)
#define I2C_ISR_ADDR      (1U << 3)
#define I2C_ISR_NACKF     (1U << 4)
#define I2C_ISR_STOPF     (1U << 5)
#define I2C_ISR_TC        (1U << 6)
#define I2C_ISR_TCR       (1U << 7)
#define I2C_ISR_BERR      (1U << 8)
#define I2C_ISR_ARLO      (1U << 9)
#define I2C_ISR_OVR       (1U << 10)
#define I2C_ISR_BUSY      (1U << 15)
#define I2C_ISR_DIR       (1U << 16)
#define I2C_ISR_ADDCODE_Pos 17U
#define I2C_ISR_ADDCODE_Msk (0x7FU << 17)

// ICR bits.
#define I2C_ICR_ADDRCF    (1U << 3)
#define I2C_ICR_NACKCF    (1U << 4)
#define I2C_ICR_STOPCF    (1U << 5)
#define I2C_ICR_BERRCF    (1U << 8)
#define I2C_ICR_ARLOCF    (1U << 9)
#define I2C_ICR_OVRCF     (1U << 10)

// LL constants, with the values of the HAL headers.
#define LL_I2C_MODE_I2C              0x00000000U
#define LL_I2C_ANALOGFILTER_ENABLE   0x00000000U
#define LL_I2C_ANALOGFILTER_DISABLE  I2C_CR1_ANFOFF
#define LL_I2C_ACK                   0x00000000U
#define LL_I2C_NACK                  0x00000001U
#define LL_I2C_OWNADDRESS1_7BIT      0x00000000U
#define LL_I2C_OWNADDRESS1_10BIT     I2C_OAR1_OA1MODE
#define LL_I2C_OWNADDRESS2_NOMASK    0x00000000U
#define LL_I2C_DIRECTION_WRITE       0x00000000U
#define LL_I2C_DIRECTION_READ        I2C_ISR_DIR

enum ErrorStatus {
	SUCCESS = 0x00U,
	ERROR = 0x01U
};


struct I2C_TypeDef;


// Model state. The test resets it before each case.
inline std::vector<uint32> simWritten;
inline std::vector<uint32> simCr2Writes;
inline std::deque<uint8> simRxQueue;
inline uint32 simInitTiming = 0;
inline uint32 simInitOwnAddress1 = 0;
inline uint32 simInitOwnAddressSize = 0;
inline uint32 simInitAnalogFilter = 0;
inline uint32 simInitDigitalFilter = 0;


inline void SimResetModel() {
	simWritten.clear();
	simCr2Writes.clear();
	simRxQueue.clear();
	simInitTiming = 0;
	simInitOwnAddress1 = 0;
	simInitOwnAddressSize = 0;
	simInitAnalogFilter = 0;
	simInitDigitalFilter = 0;
}


// A status read advances the tick, since a wait loop reads it on every pass, as in the F4 model.
inline uint32 SimStepTickRead(uint32 value) {
	SimStepTick();
	return value;
}


// The transmit data register. A write records the byte and clears the TXIS and TXE flags, as the part does once the byte is moved
// to the shift register.
struct SimTransmitDataRegister {
	I2C_TypeDef *owner = nullptr;

	SimTransmitDataRegister& operator=(uint32 value);
};


// The receive data register. A read returns the next queued byte, or 0xEE when none is queued.
struct SimReceiveDataRegister {
	operator uint32() const {
		if (simRxQueue.empty()) {
			return 0xEE;
		}

		uint8 value = simRxQueue.front();
		simRxQueue.pop_front();
		return value;
	}
};


// The interrupt clear register. A write clears every flag whose bit is set in the value.
struct SimInterruptClearRegister {
	I2C_TypeDef *owner = nullptr;

	SimInterruptClearRegister& operator=(uint32 bits);
};


// The control register 2. Every write is recorded, so a test sees the slave addressing and the transfer size the adapter set.
struct SimControlRegister2 {
	uint32 value = 0;

	SimControlRegister2& operator=(uint32 newValue) {
		value = newValue;
		simCr2Writes.push_back(newValue);
		return *this;
	}

	operator uint32() const {
		return value;
	}
};


struct I2C_TypeDef {
	uint32 CR1 = 0;
	SimControlRegister2 CR2;
	uint32 OAR1 = 0;
	uint32 OAR2 = 0;
	uint32 TIMINGR = 0;
	uint32 TIMEOUTR = 0;
	uint32 ISR = 0;
	SimInterruptClearRegister ICR;
	uint32 PECR = 0;
	SimReceiveDataRegister RXDR;
	SimTransmitDataRegister TXDR;


	I2C_TypeDef() {
		ICR.owner = this;
		TXDR.owner = this;
	}
};


struct LL_I2C_InitTypeDef {
	uint32 PeripheralMode = 0;
	uint32 Timing = 0;
	uint32 AnalogFilter = 0;
	uint32 DigitalFilter = 0;
	uint32 OwnAddress1 = 0;
	uint32 TypeAcknowledge = 0;
	uint32 OwnAddrSize = 0;
};


inline SimTransmitDataRegister& SimTransmitDataRegister::operator=(uint32 value) {
	simWritten.push_back(value & 0xFFU);
	owner->ISR &= ~(I2C_ISR_TXIS | I2C_ISR_TXE);
	return *this;
}


inline SimInterruptClearRegister& SimInterruptClearRegister::operator=(uint32 bits) {
	owner->ISR &= ~bits;
	return *this;
}


inline ErrorStatus LL_I2C_Init(I2C_TypeDef *i2cx, LL_I2C_InitTypeDef *init) {
	simInitTiming = init->Timing;
	simInitOwnAddress1 = init->OwnAddress1;
	simInitOwnAddressSize = init->OwnAddrSize;
	simInitAnalogFilter = init->AnalogFilter;
	simInitDigitalFilter = init->DigitalFilter;

	i2cx->TIMINGR = init->Timing;
	i2cx->OAR1 = (i2cx->OAR1 & ~(I2C_OAR1_OA1 | I2C_OAR1_OA1MODE)) | init->OwnAddress1 | init->OwnAddrSize;
	i2cx->CR1 = (i2cx->CR1 & ~(I2C_CR1_ANFOFF | (0xFU << 8))) | init->AnalogFilter | (init->DigitalFilter << 8);
	return SUCCESS;
}


// The own address is the 7-bit address in bits 7:1 of OAR1, and OA1EN enables it. The address is written as the caller gives it, so
// a caller that passes the address unshifted puts it in the wrong bits; the host test reads OAR1 to see which bits were used.
inline void LL_I2C_SetOwnAddress1(I2C_TypeDef *i2cx, uint32 ownAddress, uint32 addressSize) {
	i2cx->OAR1 = (i2cx->OAR1 & ~(I2C_OAR1_OA1 | I2C_OAR1_OA1MODE)) | ownAddress | addressSize;
}


inline void LL_I2C_EnableOwnAddress1(I2C_TypeDef *i2cx) { i2cx->OAR1 |= I2C_OAR1_OA1EN; }
inline void LL_I2C_DisableOwnAddress1(I2C_TypeDef *i2cx) { i2cx->OAR1 &= ~I2C_OAR1_OA1EN; }

inline void LL_I2C_SetOwnAddress2(I2C_TypeDef *i2cx, uint32 ownAddress, uint32 mask) {
	i2cx->OAR2 = (i2cx->OAR2 & ~(0xFFU | (0x7U << 8))) | ownAddress | mask;
}

inline void LL_I2C_EnableOwnAddress2(I2C_TypeDef *i2cx) { i2cx->OAR2 |= I2C_OAR2_OA2EN; }
inline void LL_I2C_DisableOwnAddress2(I2C_TypeDef *i2cx) { i2cx->OAR2 &= ~I2C_OAR2_OA2EN; }
inline void LL_I2C_EnableGeneralCall(I2C_TypeDef *i2cx) { i2cx->CR1 |= I2C_CR1_GCEN; }
inline void LL_I2C_DisableGeneralCall(I2C_TypeDef *i2cx) { i2cx->CR1 &= ~I2C_CR1_GCEN; }
inline void LL_I2C_EnableClockStretching(I2C_TypeDef *i2cx) { i2cx->CR1 &= ~I2C_CR1_NOSTRETCH; }
inline void LL_I2C_DisableClockStretching(I2C_TypeDef *i2cx) { i2cx->CR1 |= I2C_CR1_NOSTRETCH; }
inline void LL_I2C_EnableAutoEndMode(I2C_TypeDef *i2cx) { i2cx->CR2 = i2cx->CR2 | I2C_CR2_AUTOEND; }
inline void LL_I2C_DisableAutoEndMode(I2C_TypeDef *i2cx) { i2cx->CR2 = i2cx->CR2 & ~I2C_CR2_AUTOEND; }

inline void LL_I2C_Enable(I2C_TypeDef *i2cx) { i2cx->CR1 |= I2C_CR1_PE; }
inline void LL_I2C_Disable(I2C_TypeDef *i2cx) { i2cx->CR1 &= ~I2C_CR1_PE; }


inline void LL_I2C_EnableIT_ADDR(I2C_TypeDef *i2cx) { i2cx->CR1 |= I2C_CR1_ADDRIE; }
inline void LL_I2C_DisableIT_ADDR(I2C_TypeDef *i2cx) { i2cx->CR1 &= ~I2C_CR1_ADDRIE; }
inline void LL_I2C_EnableIT_NACK(I2C_TypeDef *i2cx) { i2cx->CR1 |= I2C_CR1_NACKIE; }
inline void LL_I2C_DisableIT_NACK(I2C_TypeDef *i2cx) { i2cx->CR1 &= ~I2C_CR1_NACKIE; }
inline void LL_I2C_EnableIT_STOP(I2C_TypeDef *i2cx) { i2cx->CR1 |= I2C_CR1_STOPIE; }
inline void LL_I2C_DisableIT_STOP(I2C_TypeDef *i2cx) { i2cx->CR1 &= ~I2C_CR1_STOPIE; }
inline void LL_I2C_EnableIT_TC(I2C_TypeDef *i2cx) { i2cx->CR1 |= I2C_CR1_TCIE; }
inline void LL_I2C_DisableIT_TC(I2C_TypeDef *i2cx) { i2cx->CR1 &= ~I2C_CR1_TCIE; }
inline void LL_I2C_EnableIT_ERR(I2C_TypeDef *i2cx) { i2cx->CR1 |= I2C_CR1_ERRIE; }
inline void LL_I2C_DisableIT_ERR(I2C_TypeDef *i2cx) { i2cx->CR1 &= ~I2C_CR1_ERRIE; }
inline void LL_I2C_EnableIT_TX(I2C_TypeDef *i2cx) { i2cx->CR1 |= I2C_CR1_TXIE; }
inline void LL_I2C_DisableIT_TX(I2C_TypeDef *i2cx) { i2cx->CR1 &= ~I2C_CR1_TXIE; }
inline void LL_I2C_EnableIT_RX(I2C_TypeDef *i2cx) { i2cx->CR1 |= I2C_CR1_RXIE; }
inline void LL_I2C_DisableIT_RX(I2C_TypeDef *i2cx) { i2cx->CR1 &= ~I2C_CR1_RXIE; }

inline uint32 LL_I2C_IsEnabledIT_ADDR(I2C_TypeDef *i2cx) { return (i2cx->CR1 & I2C_CR1_ADDRIE) != 0; }
inline uint32 LL_I2C_IsEnabledIT_ERR(I2C_TypeDef *i2cx) { return (i2cx->CR1 & I2C_CR1_ERRIE) != 0; }
inline uint32 LL_I2C_IsEnabledIT_TX(I2C_TypeDef *i2cx) { return (i2cx->CR1 & I2C_CR1_TXIE) != 0; }
inline uint32 LL_I2C_IsEnabledIT_RX(I2C_TypeDef *i2cx) { return (i2cx->CR1 & I2C_CR1_RXIE) != 0; }


inline uint32 LL_I2C_IsActiveFlag_ADDR(I2C_TypeDef *i2cx) { return SimStepTickRead(i2cx->ISR) & I2C_ISR_ADDR; }
inline uint32 LL_I2C_IsActiveFlag_TXIS(I2C_TypeDef *i2cx) { return SimStepTickRead(i2cx->ISR) & I2C_ISR_TXIS; }
inline uint32 LL_I2C_IsActiveFlag_TXE(I2C_TypeDef *i2cx) { return SimStepTickRead(i2cx->ISR) & I2C_ISR_TXE; }
inline uint32 LL_I2C_IsActiveFlag_RXNE(I2C_TypeDef *i2cx) { return SimStepTickRead(i2cx->ISR) & I2C_ISR_RXNE; }
inline uint32 LL_I2C_IsActiveFlag_NACK(I2C_TypeDef *i2cx) { return SimStepTickRead(i2cx->ISR) & I2C_ISR_NACKF; }
inline uint32 LL_I2C_IsActiveFlag_STOP(I2C_TypeDef *i2cx) { return SimStepTickRead(i2cx->ISR) & I2C_ISR_STOPF; }
inline uint32 LL_I2C_IsActiveFlag_TC(I2C_TypeDef *i2cx) { return SimStepTickRead(i2cx->ISR) & I2C_ISR_TC; }
inline uint32 LL_I2C_IsActiveFlag_TCR(I2C_TypeDef *i2cx) { return SimStepTickRead(i2cx->ISR) & I2C_ISR_TCR; }
inline uint32 LL_I2C_IsActiveFlag_BERR(I2C_TypeDef *i2cx) { return SimStepTickRead(i2cx->ISR) & I2C_ISR_BERR; }
inline uint32 LL_I2C_IsActiveFlag_ARLO(I2C_TypeDef *i2cx) { return SimStepTickRead(i2cx->ISR) & I2C_ISR_ARLO; }
inline uint32 LL_I2C_IsActiveFlag_OVR(I2C_TypeDef *i2cx) { return SimStepTickRead(i2cx->ISR) & I2C_ISR_OVR; }
inline uint32 LL_I2C_IsActiveFlag_BUSY(I2C_TypeDef *i2cx) { return SimStepTickRead(i2cx->ISR) & I2C_ISR_BUSY; }

inline void LL_I2C_ClearFlag_ADDR(I2C_TypeDef *i2cx) { i2cx->ICR = I2C_ICR_ADDRCF; }
inline void LL_I2C_ClearFlag_NACK(I2C_TypeDef *i2cx) { i2cx->ICR = I2C_ICR_NACKCF; }
inline void LL_I2C_ClearFlag_STOP(I2C_TypeDef *i2cx) { i2cx->ICR = I2C_ICR_STOPCF; }
inline void LL_I2C_ClearFlag_BERR(I2C_TypeDef *i2cx) { i2cx->ICR = I2C_ICR_BERRCF; }
inline void LL_I2C_ClearFlag_ARLO(I2C_TypeDef *i2cx) { i2cx->ICR = I2C_ICR_ARLOCF; }
inline void LL_I2C_ClearFlag_OVR(I2C_TypeDef *i2cx) { i2cx->ICR = I2C_ICR_OVRCF; }
inline void LL_I2C_ClearFlag_TXE(I2C_TypeDef *i2cx) { i2cx->ISR |= I2C_ISR_TXE; }

inline uint32 LL_I2C_GetAddressMatchCode(I2C_TypeDef *i2cx) { return (i2cx->ISR & I2C_ISR_ADDCODE_Msk) >> 16U; }
inline uint32 LL_I2C_GetTransferDirection(I2C_TypeDef *i2cx) { return i2cx->ISR & I2C_ISR_DIR; }

inline void LL_I2C_TransmitData8(I2C_TypeDef *i2cx, uint8 data) { i2cx->TXDR = data; }
inline uint8 LL_I2C_ReceiveData8(I2C_TypeDef *i2cx) { return static_cast<uint8>(static_cast<uint32>(i2cx->RXDR)); }
