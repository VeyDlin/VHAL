#pragma once
// Register model of the STM32F1 FLASH interface for the host tests: the FLASH block with the CMSIS field names, the option bytes, the flash-size
// register, and the vendor names and bit values that FLASHAdapterF1.h uses (stm32f103xb.h). A test defines STM32F103xG before it includes this
// file for the XL density, and then the second bank's registers (KEYR2, SR2, CR2, AR2) exist too, as in stm32f103xg.h.
//
// The model runs the operations that the adapter starts, so a test sees the device's sequence:
//  - a key register unlocks its bank when the two keys come in order: KEYR clears LOCK, OPTKEYR sets OPTWRE;
//  - a control register drops a write that clears LOCK while LOCK is set, as the device does;
//  - a write of STRT starts the operation that PER, MER or OPTER selects. Reading SR shows BSY while it runs. The first read after the start
//    shows BSY low (ES096 section 2.2.11), and the operation then runs for a set number of reads and ends with EOP set;
//  - SR is write-one-to-clear, as on the device;
//  - OB->RDP takes a value only while OPTPG and OPTWRE are set, and an option erase sets it to the erased value.
// Every read of SR is a read of a peripheral flag, so it calls SimStepTick(), and the waits of the adapter end by their timeouts.
#include <SimTick.h>
#include <cstdint>


#define FLASH_BASE 0x08000000U
#define FLASHSIZE_BASE (reinterpret_cast<uintptr_t>(&FakeFlashSizeRegister))

#define FLASH_KEY1_Pos (0U)
#define FLASH_KEY1_Msk (0x45670123U << FLASH_KEY1_Pos)
#define FLASH_KEY1 FLASH_KEY1_Msk
#define FLASH_KEY2_Pos (0U)
#define FLASH_KEY2_Msk (0xCDEF89ABU << FLASH_KEY2_Pos)
#define FLASH_KEY2 FLASH_KEY2_Msk
#define FLASH_OPTKEY1 FLASH_KEY1
#define FLASH_OPTKEY2 FLASH_KEY2

#define RDP_KEY_Pos (0U)
#define RDP_KEY_Msk (0xA5U << RDP_KEY_Pos)
#define RDP_KEY RDP_KEY_Msk

#define FLASH_SR_BSY_Pos (0U)
#define FLASH_SR_BSY_Msk (0x1U << FLASH_SR_BSY_Pos)
#define FLASH_SR_BSY FLASH_SR_BSY_Msk
#define FLASH_SR_PGERR_Pos (2U)
#define FLASH_SR_PGERR_Msk (0x1U << FLASH_SR_PGERR_Pos)
#define FLASH_SR_PGERR FLASH_SR_PGERR_Msk
#define FLASH_SR_WRPRTERR_Pos (4U)
#define FLASH_SR_WRPRTERR_Msk (0x1U << FLASH_SR_WRPRTERR_Pos)
#define FLASH_SR_WRPRTERR FLASH_SR_WRPRTERR_Msk
#define FLASH_SR_EOP_Pos (5U)
#define FLASH_SR_EOP_Msk (0x1U << FLASH_SR_EOP_Pos)
#define FLASH_SR_EOP FLASH_SR_EOP_Msk

#define FLASH_CR_PG_Pos (0U)
#define FLASH_CR_PG_Msk (0x1U << FLASH_CR_PG_Pos)
#define FLASH_CR_PG FLASH_CR_PG_Msk
#define FLASH_CR_PER_Pos (1U)
#define FLASH_CR_PER_Msk (0x1U << FLASH_CR_PER_Pos)
#define FLASH_CR_PER FLASH_CR_PER_Msk
#define FLASH_CR_MER_Pos (2U)
#define FLASH_CR_MER_Msk (0x1U << FLASH_CR_MER_Pos)
#define FLASH_CR_MER FLASH_CR_MER_Msk
#define FLASH_CR_OPTPG_Pos (4U)
#define FLASH_CR_OPTPG_Msk (0x1U << FLASH_CR_OPTPG_Pos)
#define FLASH_CR_OPTPG FLASH_CR_OPTPG_Msk
#define FLASH_CR_OPTER_Pos (5U)
#define FLASH_CR_OPTER_Msk (0x1U << FLASH_CR_OPTER_Pos)
#define FLASH_CR_OPTER FLASH_CR_OPTER_Msk
#define FLASH_CR_STRT_Pos (6U)
#define FLASH_CR_STRT_Msk (0x1U << FLASH_CR_STRT_Pos)
#define FLASH_CR_STRT FLASH_CR_STRT_Msk
#define FLASH_CR_LOCK_Pos (7U)
#define FLASH_CR_LOCK_Msk (0x1U << FLASH_CR_LOCK_Pos)
#define FLASH_CR_LOCK FLASH_CR_LOCK_Msk
#define FLASH_CR_OPTWRE_Pos (9U)
#define FLASH_CR_OPTWRE_Msk (0x1U << FLASH_CR_OPTWRE_Pos)
#define FLASH_CR_OPTWRE FLASH_CR_OPTWRE_Msk

#define FLASH_OBR_RDPRT_Pos (1U)
#define FLASH_OBR_RDPRT_Msk (0x1U << FLASH_OBR_RDPRT_Pos)
#define FLASH_OBR_RDPRT FLASH_OBR_RDPRT_Msk

#if defined(STM32F103xG)
#define FLASH_BANK1_END 0x0807FFFFU

#define FLASH_SR2_BSY_Pos (0U)
#define FLASH_SR2_BSY_Msk (0x1U << FLASH_SR2_BSY_Pos)
#define FLASH_SR2_BSY FLASH_SR2_BSY_Msk
#define FLASH_SR2_PGERR_Pos (2U)
#define FLASH_SR2_PGERR_Msk (0x1U << FLASH_SR2_PGERR_Pos)
#define FLASH_SR2_PGERR FLASH_SR2_PGERR_Msk
#define FLASH_SR2_WRPRTERR_Pos (4U)
#define FLASH_SR2_WRPRTERR_Msk (0x1U << FLASH_SR2_WRPRTERR_Pos)
#define FLASH_SR2_WRPRTERR FLASH_SR2_WRPRTERR_Msk
#define FLASH_SR2_EOP_Pos (5U)
#define FLASH_SR2_EOP_Msk (0x1U << FLASH_SR2_EOP_Pos)
#define FLASH_SR2_EOP FLASH_SR2_EOP_Msk

#define FLASH_CR2_LOCK_Pos (7U)
#define FLASH_CR2_LOCK_Msk (0x1U << FLASH_CR2_LOCK_Pos)
#define FLASH_CR2_LOCK FLASH_CR2_LOCK_Msk
#endif


struct FlashControlModel;


// The operation that the last start selected, and the phases its reads count down. The control register that started it is kept, so that
// the end can clear STRT as the device does.
struct FlashOperationModel {
	FlashControlModel* control = nullptr;
	bool active = false;
	uint32_t bank = 0;
	uint32_t kindBits = 0;
	uint32_t delayReads = 0;
	uint32_t busyReads = 0;
	// BSY stays high while this is set. A test sets it to show a timeout.
	bool stuck = false;
	uint32_t startedCount = 0;
	uint32_t completedPageErases = 0;
	uint32_t completedMassErases = 0;
	uint32_t completedOptionErases = 0;
};


inline FlashOperationModel FakeFlashOperation;


// The control register of a bank. A write that clears LOCK while LOCK is set is dropped, and a write of STRT from 0 starts the operation.
struct FlashControlModel {
	uint32_t value = 0;
	uint32_t bank = 0;
	uint32_t droppedWrites = 0;


	operator uint32_t() const {
		return value;
	}


	FlashControlModel& operator=(uint32_t written) {
		if ((value & FLASH_CR_LOCK_Msk) != 0 && (written & FLASH_CR_LOCK_Msk) == 0) {
			droppedWrites++;
			return *this;
		}

		uint32_t wasStarted = value & FLASH_CR_STRT_Msk;
		value = written;
		if (wasStarted == 0 && (written & FLASH_CR_STRT_Msk) != 0) {
			StartOperation();
		}

		return *this;
	}


private:
	void StartOperation() {
		FakeFlashOperation.control = this;
		FakeFlashOperation.active = true;
		FakeFlashOperation.bank = bank;
		FakeFlashOperation.kindBits = value & (FLASH_CR_PER_Msk | FLASH_CR_MER_Msk | FLASH_CR_OPTER_Msk);
		FakeFlashOperation.delayReads = 1;
		FakeFlashOperation.busyReads = 3;
		FakeFlashOperation.startedCount++;
	}
};


// A key register. Two keys in order unlock: KEYR clears LOCK of its bank, and OPTKEYR sets OPTWRE.
struct FlashKeyModel {
	FlashControlModel* control = nullptr;
	bool optionKeys = false;
	uint32_t step = 0;


	FlashKeyModel& operator=(uint32_t key) {
		if (step == 0 && key == FLASH_KEY1_Msk) {
			step = 1;
			return *this;
		}

		if (step == 1 && key == FLASH_KEY2_Msk) {
			step = 0;
			if (optionKeys) {
				control->value |= FLASH_CR_OPTWRE_Msk;
			} else {
				control->value &= ~FLASH_CR_LOCK_Msk;
			}

			return *this;
		}

		step = 0;
		return *this;
	}
};


// One option-byte halfword. It takes a value only while OPTPG and OPTWRE are set in the control register of bank 1.
struct FlashOptionHalfWordModel {
	uint16_t value = 0xFFFF;
	FlashControlModel* control = nullptr;
	uint32_t ignoredWrites = 0;


	operator uint16_t() const {
		return value;
	}


	FlashOptionHalfWordModel& operator=(uint16_t written) {
		if (control != nullptr && (control->value & FLASH_CR_OPTPG_Msk) != 0 && (control->value & FLASH_CR_OPTWRE_Msk) != 0) {
			value = written;
		} else {
			ignoredWrites++;
		}

		return *this;
	}
};


typedef struct {
	FlashOptionHalfWordModel RDP;
	uint16_t USER;
	uint16_t Data0;
	uint16_t Data1;
	uint16_t WRP0;
	uint16_t WRP1;
	uint16_t WRP2;
	uint16_t WRP3;
} OB_TypeDef;


inline OB_TypeDef FakeOptionBytes;
#define OB (&FakeOptionBytes)


// The status register. Its busy flag follows the operation of its bank, and its flags are write-one-to-clear.
struct FlashStatusModel {
	mutable uint32_t flags = 0;
	uint32_t bank = 0;


	operator uint32_t() const {
		SimStepTick();

		uint32_t busy = 0;
		if (FakeFlashOperation.active && FakeFlashOperation.bank == bank) {
			if (FakeFlashOperation.delayReads > 0) {
				FakeFlashOperation.delayReads--;
			} else if (FakeFlashOperation.stuck) {
				busy = FLASH_SR_BSY_Msk;
			} else if (FakeFlashOperation.busyReads > 0) {
				FakeFlashOperation.busyReads--;
				busy = FLASH_SR_BSY_Msk;
			} else {
				EndOperation();
			}
		}

		return flags | busy;
	}


	FlashStatusModel& operator=(uint32_t written) {
		flags &= ~(written & (FLASH_SR_EOP_Msk | FLASH_SR_PGERR_Msk | FLASH_SR_WRPRTERR_Msk));
		return *this;
	}


private:
	void EndOperation() const {
		FlashOperationModel& operation = FakeFlashOperation;
		operation.active = false;
		operation.control->value &= ~FLASH_CR_STRT_Msk;

		if ((operation.kindBits & FLASH_CR_PER_Msk) != 0) {
			operation.completedPageErases++;
		}

		if ((operation.kindBits & FLASH_CR_MER_Msk) != 0) {
			operation.completedMassErases++;
		}

		if ((operation.kindBits & FLASH_CR_OPTER_Msk) != 0) {
			operation.completedOptionErases++;
			FakeOptionBytes.RDP.value = 0xFFFF;
		}

		flags |= FLASH_SR_EOP_Msk;
	}
};


typedef struct {
	volatile uint32_t ACR;
	FlashKeyModel KEYR;
	FlashKeyModel OPTKEYR;
	FlashStatusModel SR;
	FlashControlModel CR;
	volatile uint32_t AR;
	volatile uint32_t RESERVED;
	volatile uint32_t OBR;
	volatile uint32_t WRPR;
#if defined(STM32F103xG)
	uint32_t RESERVED1[8];
	FlashKeyModel KEYR2;
	uint32_t RESERVED2;
	FlashStatusModel SR2;
	FlashControlModel CR2;
	volatile uint32_t AR2;
#endif
} FLASH_TypeDef;


inline FLASH_TypeDef FakeFlashRegisters;
inline uint16_t FakeFlashSizeRegister = 0;
#define FLASH (&FakeFlashRegisters)


// Resets the model to a part as the reset leaves it: both banks locked, the option bytes erased, nothing running. The key registers and the
// option halfword point at the control registers of the global objects, so the pointers are set after the fields are reset.
inline void ResetFlashModel() {
	FakeFlashOperation = FlashOperationModel();
	FakeOptionBytes = OB_TypeDef();

	FakeFlashRegisters = FLASH_TypeDef();
	FakeFlashRegisters.CR.value = FLASH_CR_LOCK_Msk;
	FakeFlashRegisters.CR.bank = 0;
	FakeFlashRegisters.SR.bank = 0;
	FakeFlashRegisters.KEYR.control = &FakeFlashRegisters.CR;
	FakeFlashRegisters.OPTKEYR.control = &FakeFlashRegisters.CR;
	FakeFlashRegisters.OPTKEYR.optionKeys = true;
	FakeOptionBytes.RDP.control = &FakeFlashRegisters.CR;

#if defined(STM32F103xG)
	FakeFlashRegisters.CR2.value = FLASH_CR2_LOCK_Msk;
	FakeFlashRegisters.CR2.bank = 1;
	FakeFlashRegisters.SR2.bank = 1;
	FakeFlashRegisters.KEYR2.control = &FakeFlashRegisters.CR2;
#endif

	FakeFlashSizeRegister = 0;
}
