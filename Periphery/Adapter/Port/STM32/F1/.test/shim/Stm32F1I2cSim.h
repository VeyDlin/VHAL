#pragma once
// Register model of the STM32F1 I2C peripheral (I2C v1, RM0008 chapter 26) for the host tests. It has the CMSIS bit names and the
// LL functions that I2cAdapterF1.h reaches, and nothing else. The test drives the bus by hand: it sets the status flags before each
// interrupt, and it reads back what the adapter wrote to DR and CR1. The model sees every write, whether it comes through an LL
// call or a direct register access: a rising START bit starts a transfer, and a DR write after it is the address byte, which
// clears START as the hardware does. In auto mode, START raises SB and the address byte acknowledges or refuses the device through
// ADDR or AF, so the blocking CheckDevice and Scan run unchanged.
#include <System/System.h>
#include <SimTick.h>
#include <deque>
#include <functional>
#include <vector>


// CR1 bits.
#define I2C_CR1_PE       (1U << 0)
#define I2C_CR1_START    (1U << 8)
#define I2C_CR1_STOP     (1U << 9)
#define I2C_CR1_ACK      (1U << 10)
#define I2C_CR1_POS      (1U << 11)
#define I2C_CR1_NOSTRETCH (1U << 7)
#define I2C_CR1_SWRST    (1U << 15)

// CR2 interrupt enables.
#define I2C_CR2_ITERREN  (1U << 8)
#define I2C_CR2_ITEVTEN  (1U << 9)
#define I2C_CR2_ITBUFEN  (1U << 10)

// SR1 status bits and their positions.
#define I2C_SR1_SB       (1U << 0)
#define I2C_SR1_ADDR     (1U << 1)
#define I2C_SR1_BTF      (1U << 2)
#define I2C_SR1_STOPF    (1U << 4)
#define I2C_SR1_RXNE     (1U << 6)
#define I2C_SR1_TXE      (1U << 7)
#define I2C_SR1_BERR     (1U << 8)
#define I2C_SR1_ARLO     (1U << 9)
#define I2C_SR1_AF       (1U << 10)
#define I2C_SR1_OVR      (1U << 11)

#define I2C_SR1_SB_Pos    0U
#define I2C_SR1_ADDR_Pos  1U
#define I2C_SR1_BTF_Pos   2U
#define I2C_SR1_STOPF_Pos 4U
#define I2C_SR1_RXNE_Pos  6U
#define I2C_SR1_TXE_Pos   7U
#define I2C_SR1_AF_Pos    10U

// SR2 status bits. TRA is set when the slave transmits, that is when the master reads (I2C_Slave_ADDR in ST's HAL).
#define I2C_SR2_BUSY     (1U << 1)
#define I2C_SR2_BUSY_Pos 1U
#define I2C_SR2_TRA      (1U << 2)


// Flag status, as in the HAL definitions.
typedef enum {
	RESET = 0,
	SET = 1
} FlagStatus;


// LL constants.
#define LL_I2C_MODE_I2C          0x00000000U
#define LL_I2C_DUTYCYCLE_2       0x00000000U
#define LL_I2C_DUTYCYCLE_16_9    0x00000001U
#define LL_I2C_ACK               0x00000000U
#define LL_I2C_NACK              0x00000001U
#define LL_I2C_OWNADDRESS1_7BIT  0x00000000U
// The values of LL_I2C_GetTransferDirection, as stm32f1xx_ll_i2c.h defines them: WRITE is the TRA bit.
#define LL_I2C_DIRECTION_WRITE   I2C_SR2_TRA
#define LL_I2C_DIRECTION_READ    0x00000000U


struct I2C_TypeDef;


// Model state. The test resets it before each case.
inline std::vector<uint32> simWritten;
inline std::deque<uint8> simRxQueue;
inline bool simAutoAck = false;
inline std::vector<uint32> simAckDevices;
inline bool simAddressPending = false;
inline uint32 simStartCount = 0;
inline uint32 simStopCount = 0;
inline uint32 simInitClockSpeed = 0;
// A test turns this on to leave BUSY set after each STOP, as a bus that has not gone idle does.
inline bool simStopLeavesBusy = false;
// Set by an SR1 read that finds ADDR set, and cleared by the next SR2 read. The reference manual clears ADDR by reading SR1 and then
// SR2 (LL_I2C_ClearFlag_ADDR in stm32f1xx_ll_i2c.h), so an SR2 read that follows such an SR1 read clears ADDR.
inline bool simSr1AddrSeen = false;
// The number of ADDR clears made by an SR2 read after an SR1 read with ADDR set.
inline uint32 simAddressClearCount = 0;
// The critical-section depth (simCriticalDepth, the USB shim) at the last EVT enable. The hold release enables ITEVTEN inside its section.
inline int simLastEvtEnableDepth = -1;


// Runs inside the reset pulse, after the software reset is set and before the listen enables are cleared. A test raises a match here to
// model an interrupt that arrives while the reset starts.
inline std::function<void()> simOnReset;


inline void SimResetModel() {
	simWritten.clear();
	simRxQueue.clear();
	simAutoAck = false;
	simAckDevices.clear();
	simAddressPending = false;
	simStartCount = 0;
	simStopCount = 0;
	simInitClockSpeed = 0;
	simStopLeavesBusy = false;
	simSr1AddrSeen = false;
	simAddressClearCount = 0;
	simOnReset = nullptr;
	simLastEvtEnableDepth = -1;
}


// The control register. A rising START bit starts a transfer and a rising STOP bit ends one. Writes go through the proxy so
// that the model sees the edge whether the adapter uses an LL call or a direct access.
struct SimControlRegister {
	I2C_TypeDef *owner = nullptr;
	uint32 value = 0;

	SimControlRegister& operator=(uint32 newValue);
	SimControlRegister& operator|=(uint32 bits);
	SimControlRegister& operator&=(uint32 bits);
	operator uint32() const {
		return value;
	}
};


// The data register. A write records the byte, and the byte after a START is the address: it acknowledges or refuses the
// device when auto mode is on. A read returns the next queued byte, or 0xEE when none is queued.
struct SimDataRegister {
	I2C_TypeDef *owner = nullptr;

	SimDataRegister& operator=(uint32 value);
	operator uint32() const;
};


// A status register. A read advances the tick, since a wait loop reads it on every pass; a write and a bit operation do not.
// The bits in suppressed never rise: the model holds them down, so a test can stall the wait for them.
struct SimStatusRegister {
	uint32 value = 0;
	uint32 suppressed = 0;

	SimStatusRegister& operator=(uint32 newValue) {
		value = newValue & ~suppressed;
		return *this;
	}

	SimStatusRegister& operator|=(uint32 bits) {
		value |= bits & ~suppressed;
		return *this;
	}

	SimStatusRegister& operator&=(uint32 bits) {
		value &= bits;
		return *this;
	}

	operator uint32() const {
		SimStepTick();
		return value;
	}
};


struct I2C_TypeDef {
	SimControlRegister CR1;
	uint32 CR2 = 0;
	uint32 OAR1 = 0;
	uint32 OAR2 = 0;
	SimDataRegister DR;
	SimStatusRegister SR1;
	SimStatusRegister SR2;
	uint32 CCR = 0;
	uint32 TRISE = 0;
	uint32 FLTR = 0;


	I2C_TypeDef() {
		CR1.owner = this;
		DR.owner = this;
	}
};


struct LL_I2C_InitTypeDef {
	uint32 PeripheralMode = 0;
	uint32 ClockSpeed = 0;
	uint32 DutyCycle = 0;
	uint32 OwnAddress1 = 0;
	uint32 TypeAcknowledge = 0;
	uint32 OwnAddrSize = 0;
};


inline void SimStartTransfer(I2C_TypeDef *i2cx) {
	simStartCount++;
	simAddressPending = true;
	i2cx->CR1.value &= ~I2C_CR1_STOP;
	i2cx->SR1 = simAutoAck ? I2C_SR1_SB : 0;
}


inline SimControlRegister& SimControlRegister::operator=(uint32 newValue) {
	bool startRises = (newValue & I2C_CR1_START) != 0 && (value & I2C_CR1_START) == 0;
	bool stopRises = (newValue & I2C_CR1_STOP) != 0 && (value & I2C_CR1_STOP) == 0;

	value = newValue;
	if (stopRises) {
		simStopCount++;
		if (simStopLeavesBusy) {
			owner->SR2 |= I2C_SR2_BUSY;
		}
	}
	if (startRises) {
		SimStartTransfer(owner);
	}
	return *this;
}


inline SimControlRegister& SimControlRegister::operator|=(uint32 bits) {
	return *this = (value | bits);
}


inline SimControlRegister& SimControlRegister::operator&=(uint32 bits) {
	value &= bits;
	return *this;
}


inline SimDataRegister& SimDataRegister::operator=(uint32 value) {
	simWritten.push_back(value);

	if (simAddressPending) {
		simAddressPending = false;
		owner->CR1.value &= ~I2C_CR1_START;
		// The address phase leaves BTF clear, as the device does: BTF comes only with a data byte.
		owner->SR1 &= ~I2C_SR1_BTF;

		if (simAutoAck) {
			bool acknowledged = false;
			for (uint32 device : simAckDevices) {
				if (device == (value >> 1)) {
					acknowledged = true;
				}
			}

			owner->SR1 &= ~I2C_SR1_SB;
			if (!acknowledged) {
				owner->SR1 |= I2C_SR1_AF;
			} else {
				// An acknowledged write address leaves the data register empty (TXE). An acknowledged read address has
				// the first byte of the queue waiting (RXNE).
				owner->SR1 |= I2C_SR1_ADDR;
				if ((value & 1U) == 0) {
					owner->SR1 |= I2C_SR1_TXE;
				} else if (!simRxQueue.empty()) {
					owner->SR1 |= I2C_SR1_RXNE;
				}
			}
		}
	} else {
		// A data byte has left the shift register once the next one is written, so BTF follows every data write.
		owner->SR1 |= I2C_SR1_BTF;
	}
	return *this;
}


inline SimDataRegister::operator uint32() const {
	if (simRxQueue.empty()) {
		return 0xEE;
	}

	uint8 value = simRxQueue.front();
	simRxQueue.pop_front();
	return value;
}


inline uint32 LL_I2C_IsEnabled(I2C_TypeDef *i2cx) {
	return (i2cx->CR1 & I2C_CR1_PE) != 0;
}


inline void LL_I2C_Enable(I2C_TypeDef *i2cx) {
	i2cx->CR1 |= I2C_CR1_PE;
}


inline void LL_I2C_Disable(I2C_TypeDef *i2cx) {
	i2cx->CR1 &= ~I2C_CR1_PE;
}


// The software reset pulse (SWRST, CR1 bit 15). The model counts each set, so a test can see the pulse.
inline uint32 simResetCount = 0;


// The status values of the vendor ErrorStatus, which the I2C LL reset returns as a uint32.
typedef enum {
	SUCCESS = 0,
	ERROR = 1
} ErrorStatus;


// The calls of LL_I2C_DeInit, in order, with the instance and its CR1 and CR2 at the time of the call, so a test can see that the
// transfer was ended and its interrupt enables were off before the reset. A test sets simI2cDeInitFails to make the reset fail.
struct SimI2cDeInitCall {
	const I2C_TypeDef *instance;
	uint32 cr1AtCall;
	uint32 cr2AtCall;
};


inline std::vector<SimI2cDeInitCall> simI2cDeInitCalls;
inline bool simI2cDeInitFails = false;


// Resets the instance to its reset values, and returns SUCCESS (0) or ERROR (1), as the vendor call does. The vendor call resets
// only this instance's RCC bit.
inline uint32 LL_I2C_DeInit(I2C_TypeDef *i2cx) {
	simI2cDeInitCalls.push_back({ i2cx, i2cx->CR1, i2cx->CR2 });
	if (simI2cDeInitFails) {
		return static_cast<uint32>(ERROR);
	}

	i2cx->CR1 = 0;
	i2cx->CR2 = 0;
	i2cx->OAR1 = 0;
	i2cx->OAR2 = 0;
	i2cx->DR = 0;
	i2cx->SR1 = 0;
	i2cx->SR2 = 0;
	i2cx->CCR = 0;
	i2cx->TRISE = 0;
	i2cx->FLTR = 0;
	return static_cast<uint32>(SUCCESS);
}


// The model's assumption, which the tests rely on: the software reset clears the listen enables (ACK and the interrupt enables), so an
// adapter that keeps a listen must arm it again after the reset. The reference manual is not in the repo, so this is not checked
// against it.
inline void LL_I2C_EnableReset(I2C_TypeDef *i2cx) {
	i2cx->CR1 |= I2C_CR1_SWRST;
	if (simOnReset) {
		simOnReset();
	}
	i2cx->CR1 &= ~I2C_CR1_ACK;
	i2cx->CR2 &= ~(I2C_CR2_ITERREN | I2C_CR2_ITEVTEN | I2C_CR2_ITBUFEN);
	simResetCount++;
}


inline void LL_I2C_DisableReset(I2C_TypeDef *i2cx) {
	i2cx->CR1 &= ~I2C_CR1_SWRST;
}


// The own address goes to OAR1 as the value LL_I2C_SetOwnAddress1 writes, the address in bits 7:1 (stm32f1xx_ll_i2c.c, LL_I2C_Init).
inline void LL_I2C_Init(I2C_TypeDef *i2cx, LL_I2C_InitTypeDef *init) {
	simInitClockSpeed = init->ClockSpeed;
	i2cx->OAR1 = init->OwnAddress1 | init->OwnAddrSize;
}


inline void LL_I2C_SetOwnAddress2(I2C_TypeDef *, uint32) { }
inline void LL_I2C_DisableOwnAddress2(I2C_TypeDef *) { }
inline void LL_I2C_DisableGeneralCall(I2C_TypeDef *) { }


// NOSTRETCH is set by LL_I2C_DisableClockStretching and cleared by the enable (stm32f1xx_ll_i2c.h).
inline void LL_I2C_EnableClockStretching(I2C_TypeDef *i2cx) {
	i2cx->CR1 &= ~I2C_CR1_NOSTRETCH;
}


inline void LL_I2C_DisableClockStretching(I2C_TypeDef *i2cx) {
	i2cx->CR1 |= I2C_CR1_NOSTRETCH;
}


inline void LL_I2C_AcknowledgeNextData(I2C_TypeDef *i2cx, uint32 ack) {
	if (ack == LL_I2C_ACK) {
		i2cx->CR1 |= I2C_CR1_ACK;
	} else {
		i2cx->CR1 &= ~I2C_CR1_ACK;
	}
}


inline void LL_I2C_EnableBitPOS(I2C_TypeDef *i2cx) {
	i2cx->CR1 |= I2C_CR1_POS;
}


inline void LL_I2C_DisableBitPOS(I2C_TypeDef *i2cx) {
	i2cx->CR1 &= ~I2C_CR1_POS;
}


inline void LL_I2C_GenerateStartCondition(I2C_TypeDef *i2cx) {
	i2cx->CR1 |= I2C_CR1_START;
}


inline void LL_I2C_GenerateStopCondition(I2C_TypeDef *i2cx) {
	i2cx->CR1 |= I2C_CR1_STOP;
}


inline void LL_I2C_EnableIT_EVT(I2C_TypeDef *i2cx) {
	i2cx->CR2 |= I2C_CR2_ITEVTEN;
	simLastEvtEnableDepth = simCriticalDepth;
}
inline void LL_I2C_DisableIT_EVT(I2C_TypeDef *i2cx) { i2cx->CR2 &= ~I2C_CR2_ITEVTEN; }
inline uint32 LL_I2C_IsEnabledIT_EVT(I2C_TypeDef *i2cx) { return (i2cx->CR2 & I2C_CR2_ITEVTEN) != 0; }

inline void LL_I2C_EnableIT_BUF(I2C_TypeDef *i2cx) { i2cx->CR2 |= I2C_CR2_ITBUFEN; }
inline void LL_I2C_DisableIT_BUF(I2C_TypeDef *i2cx) { i2cx->CR2 &= ~I2C_CR2_ITBUFEN; }
inline uint32 LL_I2C_IsEnabledIT_BUF(I2C_TypeDef *i2cx) { return (i2cx->CR2 & I2C_CR2_ITBUFEN) != 0; }

inline void LL_I2C_EnableIT_ERR(I2C_TypeDef *i2cx) { i2cx->CR2 |= I2C_CR2_ITERREN; }
inline void LL_I2C_DisableIT_ERR(I2C_TypeDef *i2cx) { i2cx->CR2 &= ~I2C_CR2_ITERREN; }
inline uint32 LL_I2C_IsEnabledIT_ERR(I2C_TypeDef *i2cx) { return (i2cx->CR2 & I2C_CR2_ITERREN) != 0; }


inline uint32 LL_I2C_IsActiveFlag_SB(I2C_TypeDef *i2cx) { return (i2cx->SR1 & I2C_SR1_SB) != 0; }
// An SR1 read that finds ADDR set starts the ADDR clear sequence. The SR2 read that follows it clears ADDR.
inline uint32 LL_I2C_IsActiveFlag_ADDR(I2C_TypeDef *i2cx) {
	bool addressSet = (i2cx->SR1 & I2C_SR1_ADDR) != 0;
	if (addressSet) {
		simSr1AddrSeen = true;
	}
	return addressSet;
}
inline uint32 LL_I2C_IsActiveFlag_BTF(I2C_TypeDef *i2cx) { return (i2cx->SR1 & I2C_SR1_BTF) != 0; }
inline uint32 LL_I2C_IsActiveFlag_TXE(I2C_TypeDef *i2cx) { return (i2cx->SR1 & I2C_SR1_TXE) != 0; }
inline uint32 LL_I2C_IsActiveFlag_RXNE(I2C_TypeDef *i2cx) { return (i2cx->SR1 & I2C_SR1_RXNE) != 0; }
inline uint32 LL_I2C_IsActiveFlag_AF(I2C_TypeDef *i2cx) { return (i2cx->SR1 & I2C_SR1_AF) != 0; }
inline uint32 LL_I2C_IsActiveFlag_BERR(I2C_TypeDef *i2cx) { return (i2cx->SR1 & I2C_SR1_BERR) != 0; }
inline uint32 LL_I2C_IsActiveFlag_ARLO(I2C_TypeDef *i2cx) { return (i2cx->SR1 & I2C_SR1_ARLO) != 0; }
inline uint32 LL_I2C_IsActiveFlag_OVR(I2C_TypeDef *i2cx) { return (i2cx->SR1 & I2C_SR1_OVR) != 0; }
inline uint32 LL_I2C_IsActiveFlag_STOP(I2C_TypeDef *i2cx) { return (i2cx->SR1 & I2C_SR1_STOPF) != 0; }


// The SR2 read the adapter makes. It clears ADDR when the SR1 read before it found ADDR set, and it ends that SR1 read.
inline uint32 SimReadSr2(I2C_TypeDef *i2cx) {
	uint32 sr2 = i2cx->SR2;
	if (simSr1AddrSeen && (i2cx->SR1.value & I2C_SR1_ADDR) != 0) {
		i2cx->SR1.value &= ~I2C_SR1_ADDR;
		simAddressClearCount++;
	}
	simSr1AddrSeen = false;
	return sr2;
}


// Reads SR1 and then SR2, as the LL function does (stm32f1xx_ll_i2c.h, LL_I2C_ClearFlag_ADDR). The SR2 read clears ADDR.
inline void LL_I2C_ClearFlag_ADDR(I2C_TypeDef *i2cx) {
	simSr1AddrSeen = (i2cx->SR1 & I2C_SR1_ADDR) != 0;
	SimReadSr2(i2cx);
}


// Reads SR2 TRA (stm32f1xx_ll_i2c.h, LL_I2C_GetTransferDirection). Reading SR2 here ends any SR1 read that found ADDR set.
inline uint32 LL_I2C_GetTransferDirection(I2C_TypeDef *i2cx) {
	return SimReadSr2(i2cx) & I2C_SR2_TRA;
}


// TRA is cleared when the STOP or the acknowledge failure is cleared. This is a test assumption, a conservative model of the bus
// between transfers, not a claim of the reference manual: it makes a stale direction read visible to the tests.
inline void LL_I2C_ClearFlag_AF(I2C_TypeDef *i2cx) {
	i2cx->SR1 &= ~I2C_SR1_AF;
	i2cx->SR2 &= ~I2C_SR2_TRA;
}


inline void LL_I2C_ClearFlag_STOP(I2C_TypeDef *i2cx) {
	i2cx->SR1 &= ~I2C_SR1_STOPF;
	i2cx->SR2 &= ~I2C_SR2_TRA;
}
inline void LL_I2C_ClearFlag_BERR(I2C_TypeDef *i2cx) { i2cx->SR1 &= ~I2C_SR1_BERR; }
inline void LL_I2C_ClearFlag_ARLO(I2C_TypeDef *i2cx) { i2cx->SR1 &= ~I2C_SR1_ARLO; }
inline void LL_I2C_ClearFlag_OVR(I2C_TypeDef *i2cx) { i2cx->SR1 &= ~I2C_SR1_OVR; }


inline void LL_I2C_TransmitData8(I2C_TypeDef *i2cx, uint8 data) {
	i2cx->DR = data;
}


inline uint8 LL_I2C_ReceiveData8(I2C_TypeDef *i2cx) {
	return static_cast<uint8>(static_cast<uint32>(i2cx->DR));
}
