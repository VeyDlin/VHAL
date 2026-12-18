#pragma once
// Register model of the I2C v2 peripheral (STM32G0 and STM32G4) for the host tests. It has the CMSIS bit names and the LL functions
// that the G4 I2C adapter reaches, and nothing else.
//
// Two modes. In manual mode (the default) the test sets the interrupt status bits in ISR before each interrupt, and reads back
// what the adapter wrote to TXDR, CR2 and OAR1. In auto mode (simMasterAuto) a master transfer runs on the model: a CR2 write with
// START raises the address result (TXIS or RXNE when the device acknowledges, NACKF when it does not), each TXDR write or RXDR read
// moves the byte count on, and the end of a chunk raises TCR (RELOAD), TC (software end) or STOPF (AUTOEND or a STOP write).
// ICR is write-one-to-clear, as on the part. Every status read advances the clock, as in the F4 model.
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
#define I2C_CR2_SADD       (0x3FFU)
#define I2C_CR2_SADD_Msk   (0x3FFU)
#define I2C_CR2_RD_WRN     (1U << 10)
#define I2C_CR2_START      (1U << 13)
#define I2C_CR2_STOP       (1U << 14)
#define I2C_CR2_NACK       (1U << 15)
#define I2C_CR2_NBYTES_Pos 16U
#define I2C_CR2_NBYTES     (0xFFU << 16)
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
inline std::vector<uint32> simAckDevices;
// The number of times PE was cleared. The LL_I2C_Disable note in stm32g4xx_ll_i2c.h says a clear of PE releases SCL and SDA and
// resets the status bits, and the model clears the status bits the adapter uses.
inline uint32 simPeDisableCount = 0;
// The number of reads of PE through LL_I2C_IsEnabled. A stuck PE ignores LL_I2C_Disable, which a broken peripheral can do, so the
// adapter's read-back loop has to end on its own.
inline uint32 simPeReadBacks = 0;
inline bool simPeStuck = false;
inline bool simMasterAuto = false;
inline uint32 simInitTiming = 0;
inline uint32 simInitOwnAddress1 = 0;
inline uint32 simInitOwnAddressSize = 0;
inline uint32 simInitAnalogFilter = 0;
inline uint32 simInitDigitalFilter = 0;
inline uint32 simStartCount = 0;
inline uint32 simStopCount = 0;

// The auto-mode transfer in progress.
inline uint32 simRemaining = 0;
inline bool simAutoEnd = false;
inline bool simReload = false;
inline bool simReadChunk = false;
// A STOP write while no transfer runs stays set in CR2, and the next START is ended by that STOP at once.
inline bool simStopLatched = false;
// The data byte that the device does not acknowledge, counted over the TXDR writes of the auto model (0 for none). It is cleared
// when the NACK happens, so a test sets it once.
inline uint32 simNackDataAt = 0;
// The STOP conditions the controller sent by itself after a NACK.
inline uint32 simNackStops = 0;


// One call of LL_I2C_DeInit(): the instance, and its CR1 at the moment of the call, so a test can see which interrupt enables were off
// before the reset.
struct SimI2cDeInitCall {
	const I2C_TypeDef *instance;
	uint32 cr1Before;
};


// LL_I2C_DeInit() resets the instance through its own APB1 reset bit, so the model resets the registers of that instance only.
// Each call is recorded in simI2cDeInitCalls, and simI2cDeInitResult is the status the next call returns.
inline std::vector<SimI2cDeInitCall> simI2cDeInitCalls;
inline ErrorStatus simI2cDeInitResult = SUCCESS;


inline void SimResetModel() {
	simWritten.clear();
	simCr2Writes.clear();
	simRxQueue.clear();
	simAckDevices.clear();
	simPeDisableCount = 0;
	simPeReadBacks = 0;
	simPeStuck = false;
	simI2cDeInitCalls.clear();
	simI2cDeInitResult = SUCCESS;
	simMasterAuto = false;
	simInitTiming = 0;
	simInitOwnAddress1 = 0;
	simInitOwnAddressSize = 0;
	simInitAnalogFilter = 0;
	simInitDigitalFilter = 0;
	simStartCount = 0;
	simStopCount = 0;
	simRemaining = 0;
	simAutoEnd = false;
	simReload = false;
	simReadChunk = false;
	simStopLatched = false;
	simNackDataAt = 0;
	simNackStops = 0;
}


// A status read advances the tick, since a wait loop reads it on every pass, as in the F4 model.
inline uint32 SimStepTickRead(uint32 value) {
	SimStepTick();
	return value;
}


// Auto mode: a chunk of the transfer has no bytes left. A reload raises TCR for the adapter to program the next chunk, a
// software end raises TC, and an automatic end raises STOPF and clears BUSY.
inline void SimChunkDone(I2C_TypeDef *owner);


struct SimTransmitDataRegister {
	I2C_TypeDef *owner = nullptr;

	SimTransmitDataRegister& operator=(uint32 value);
};


struct SimReceiveDataRegister {
	I2C_TypeDef *owner = nullptr;

	operator uint32() const;
};


struct SimInterruptClearRegister {
	I2C_TypeDef *owner = nullptr;

	SimInterruptClearRegister& operator=(uint32 bits);
};


// The control register 2. Every write is recorded. In auto mode a START write starts a chunk, and a STOP write ends the transfer.
struct SimControlRegister2 {
	I2C_TypeDef *owner = nullptr;
	uint32 value = 0;

	SimControlRegister2& operator=(uint32 newValue);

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
		CR2.owner = this;
		ICR.owner = this;
		RXDR.owner = this;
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


// A NACK on the address or on a data byte: the controller sends the STOP by itself, in automatic and software end mode alike (RM0444,
// the controller transmitter). The transfer ends, the NACKF and STOPF flags are set, and BUSY is cleared. No STOP is written.
inline void SimNackStop(I2C_TypeDef *owner) {
	owner->ISR |= I2C_ISR_NACKF | I2C_ISR_STOPF;
	owner->ISR &= ~(I2C_ISR_BUSY | I2C_ISR_TXIS | I2C_ISR_TXE | I2C_ISR_TC | I2C_ISR_TCR);
	simNackStops++;
}


// Starts a chunk on the model: the address result, then the first byte or the end of an empty chunk.
inline void SimStartChunk(I2C_TypeDef *owner, uint32 cr2) {
	uint32 device = (cr2 & I2C_CR2_SADD_Msk) >> 1;
	simStartCount++;
	simReadChunk = (cr2 & I2C_CR2_RD_WRN) != 0;
	simRemaining = (cr2 & I2C_CR2_NBYTES_Msk) >> I2C_CR2_NBYTES_Pos;
	simAutoEnd = (cr2 & I2C_CR2_AUTOEND) != 0;
	simReload = (cr2 & I2C_CR2_RELOAD) != 0;

	owner->ISR &= ~(I2C_ISR_TXIS | I2C_ISR_TXE | I2C_ISR_RXNE | I2C_ISR_NACKF | I2C_ISR_STOPF | I2C_ISR_TC | I2C_ISR_TCR);
	owner->ISR |= I2C_ISR_BUSY;
	owner->ISR &= ~I2C_ISR_DIR;
	if (simReadChunk) {
		owner->ISR |= I2C_ISR_DIR;
	}

	bool acknowledged = false;
	for (uint32 known : simAckDevices) {
		if (known == device) {
			acknowledged = true;
		}
	}

	if (!acknowledged) {
		SimNackStop(owner);
		return;
	}

	if (simRemaining == 0) {
		SimChunkDone(owner);
		return;
	}

	if (simReadChunk) {
		if (!simRxQueue.empty()) {
			owner->ISR |= I2C_ISR_RXNE;
		}
	} else {
		owner->ISR |= I2C_ISR_TXIS | I2C_ISR_TXE;
	}
}


inline void SimChunkDone(I2C_TypeDef *owner) {
	if (simReload) {
		owner->ISR |= I2C_ISR_TCR;
	} else if (simAutoEnd) {
		owner->ISR |= I2C_ISR_STOPF;
		owner->ISR &= ~I2C_ISR_BUSY;
	} else {
		owner->ISR |= I2C_ISR_TC;
	}
}


inline SimControlRegister2& SimControlRegister2::operator=(uint32 newValue) {
	simCr2Writes.push_back(newValue);

	if (simMasterAuto && (newValue & I2C_CR2_STOP) != 0) {
		if ((owner->ISR & I2C_ISR_BUSY) != 0) {
			// A STOP while a transfer runs ends it after the current byte.
			simStopCount++;
			owner->ISR |= I2C_ISR_STOPF;
			owner->ISR &= ~I2C_ISR_BUSY;
			newValue &= ~I2C_CR2_STOP;
		} else {
			simStopLatched = true;
		}
	}

	if (simMasterAuto && (newValue & I2C_CR2_START) != 0 && simStopLatched) {
		// The latched STOP is detected at once: the START ends with no address phase, and the STOP bit clears.
		simStopLatched = false;
		value = newValue & ~(I2C_CR2_START | I2C_CR2_STOP);
		owner->ISR &= ~(I2C_ISR_TXIS | I2C_ISR_TXE | I2C_ISR_RXNE | I2C_ISR_NACKF | I2C_ISR_TC | I2C_ISR_TCR);
		owner->ISR |= I2C_ISR_STOPF;
		owner->ISR &= ~I2C_ISR_BUSY;
		return *this;
	}

	value = (newValue & ~(I2C_CR2_START | I2C_CR2_STOP)) | (simStopLatched ? I2C_CR2_STOP : 0U);
	if (simMasterAuto && (newValue & I2C_CR2_START) != 0) {
		SimStartChunk(owner, newValue);
	} else if (simMasterAuto && (owner->ISR & I2C_ISR_TCR) != 0) {
		// A reload: the adapter programmed the next chunk with START clear.
		owner->ISR &= ~I2C_ISR_TCR;
		simRemaining = (newValue & I2C_CR2_NBYTES_Msk) >> I2C_CR2_NBYTES_Pos;
		simAutoEnd = (newValue & I2C_CR2_AUTOEND) != 0;
		simReload = (newValue & I2C_CR2_RELOAD) != 0;
		if (simReadChunk) {
			if (!simRxQueue.empty()) {
				owner->ISR |= I2C_ISR_RXNE;
			}
		} else {
			owner->ISR |= I2C_ISR_TXIS | I2C_ISR_TXE;
		}
	}
	return *this;
}


inline SimTransmitDataRegister& SimTransmitDataRegister::operator=(uint32 value) {
	simWritten.push_back(value & 0xFFU);
	owner->ISR &= ~(I2C_ISR_TXIS | I2C_ISR_TXE);

	if (simMasterAuto && simNackDataAt != 0) {
		simNackDataAt--;
		if (simNackDataAt == 0) {
			SimNackStop(owner);
			return *this;
		}
	}

	if (simMasterAuto) {
		simRemaining--;
		if (simRemaining > 0) {
			owner->ISR |= I2C_ISR_TXIS | I2C_ISR_TXE;
		} else {
			SimChunkDone(owner);
		}
	}
	return *this;
}


inline SimReceiveDataRegister::operator uint32() const {
	uint8 value = 0xEE;
	if (!simRxQueue.empty()) {
		value = simRxQueue.front();
		simRxQueue.pop_front();
	}

	if (simMasterAuto) {
		owner->ISR &= ~I2C_ISR_RXNE;
		simRemaining--;
		if (simRemaining > 0) {
			if (!simRxQueue.empty()) {
				owner->ISR |= I2C_ISR_RXNE;
			}
		} else {
			SimChunkDone(owner);
		}
	}
	return value;
}


inline SimInterruptClearRegister& SimInterruptClearRegister::operator=(uint32 bits) {
	owner->ISR &= ~bits;
	return *this;
}


// The vendor body resets the instance through its own APB1 reset bit: the model resets the registers of that instance only.
inline ErrorStatus LL_I2C_DeInit(const I2C_TypeDef *I2Cx) {
	simI2cDeInitCalls.push_back({ I2Cx, I2Cx->CR1 });
	if (simI2cDeInitResult == ERROR) {
		return ERROR;
	}

	I2C_TypeDef *instance = const_cast<I2C_TypeDef *>(I2Cx);
	instance->CR1 = 0;
	instance->CR2.value = 0;
	instance->OAR1 = 0;
	instance->OAR2 = 0;
	instance->TIMINGR = 0;
	instance->TIMEOUTR = 0;
	instance->ISR = 0;
	return SUCCESS;
}


inline ErrorStatus LL_I2C_Init(I2C_TypeDef *i2cx, const LL_I2C_InitTypeDef *init) {
	simInitTiming = init->Timing;
	simInitOwnAddress1 = init->OwnAddress1;
	simInitOwnAddressSize = init->OwnAddrSize;
	simInitAnalogFilter = init->AnalogFilter;
	simInitDigitalFilter = init->DigitalFilter;

	i2cx->TIMINGR = init->Timing;
	i2cx->OAR1 = (i2cx->OAR1 & ~(I2C_OAR1_OA1 | I2C_OAR1_OA1MODE)) | init->OwnAddress1 | init->OwnAddrSize;
	i2cx->CR1 = (i2cx->CR1 & ~(I2C_CR1_ANFOFF | (0xFU << 8))) | init->AnalogFilter | (init->DigitalFilter << 8);

	// LL_I2C_Init ends by enabling the peripheral: "Enable the selected I2Cx Peripheral" in stm32g4xx_ll_i2c.c, lines 176-177.
	i2cx->CR1 |= I2C_CR1_PE;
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

inline void LL_I2C_Enable(I2C_TypeDef *i2cx) {
	i2cx->CR1 |= I2C_CR1_PE;
}


inline void LL_I2C_Disable(I2C_TypeDef *i2cx) {
	simPeDisableCount++;
	if (!simPeStuck) {
		i2cx->CR1 &= ~I2C_CR1_PE;
	}
	i2cx->ISR &= ~(I2C_ISR_TXIS | I2C_ISR_RXNE | I2C_ISR_ADDR | I2C_ISR_NACKF | I2C_ISR_STOPF | I2C_ISR_TC | I2C_ISR_TCR | I2C_ISR_BERR | I2C_ISR_ARLO | I2C_ISR_OVR);
}
inline uint32 LL_I2C_IsEnabled(I2C_TypeDef *i2cx) {
	simPeReadBacks++;
	return (i2cx->CR1 & I2C_CR1_PE) != 0;
}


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

inline void LL_I2C_GenerateStartCondition(I2C_TypeDef *) { }
inline void LL_I2C_GenerateStopCondition(I2C_TypeDef *i2cx) { i2cx->CR2 = i2cx->CR2 | I2C_CR2_STOP; }
