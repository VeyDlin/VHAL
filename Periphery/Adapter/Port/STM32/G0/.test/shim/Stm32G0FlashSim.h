#pragma once
// Register model of the STM32G0 FLASH interface for the host tests: the FLASH block with the CMSIS field names, the flash-size
// register, and the vendor names and bit values that FLASHAdapterG0.h uses (stm32g070xx.h, the same block in stm32g071xx.h). SR and
// ECCR are write-one-to-clear, as on the device, so the flag clears are checked. The model runs no operation: a test sets the raw
// state through .value to show a busy or faulted part.
#include <cstdint>


// Write-one-to-clear: a store clears the flags it holds, and a read gives them. A helper of the model, not a vendor name.
struct FlashFlagModel {
	uint32_t value = 0;
	uint32_t clearable = 0;

	FlashFlagModel& operator=(uint32_t written) {
		value &= ~(written & clearable);
		return *this;
	}

	// A read-modify-write: the value read, with bits set, is written back, so the flags read as 1 are cleared as on the device.
	FlashFlagModel& operator|=(uint32_t bits) {
		return *this = (value | bits);
	}

	operator uint32_t() const {
		return value;
	}
};


typedef struct {
	volatile uint32_t ACR;
	volatile uint32_t KEYR;
	volatile uint32_t OPTKEYR;
	FlashFlagModel SR;
	volatile uint32_t CR;
	FlashFlagModel ECCR;
	volatile uint32_t OPTR;
} FLASH_TypeDef;


// The registers of an idle, unlocked part. SR clears the error and EOP flags (bits 0 to 15, not BSY); ECCR clears ECCC and ECCD.
inline FLASH_TypeDef MakeFlashRegisters() {
	FLASH_TypeDef registers{};
	registers.SR.clearable = 0x0000FFFFUL;
	registers.ECCR.clearable = 0xC0000000UL;
	return registers;
}


inline FLASH_TypeDef FakeFlashRegisters = MakeFlashRegisters();
inline uint32_t FakeFlashSizeRegister = 0;


#define FLASH (&FakeFlashRegisters)
#define FLASHSIZE_BASE (reinterpret_cast<uintptr_t>(&FakeFlashSizeRegister))

#define FLASH_BASE 0x08000000UL

#define FLASH_ACR_ICEN_Msk (0x1UL << 9)
#define FLASH_ACR_ICEN FLASH_ACR_ICEN_Msk
#define FLASH_ACR_ICRST_Msk (0x1UL << 11)
#define FLASH_ACR_ICRST FLASH_ACR_ICRST_Msk
#define FLASH_ACR_LATENCY_Pos (0U)
#define FLASH_ACR_LATENCY_Msk (0x7U << FLASH_ACR_LATENCY_Pos)
#define FLASH_ACR_LATENCY FLASH_ACR_LATENCY_Msk
#define FLASH_ACR_LATENCY_0 (0x1U << FLASH_ACR_LATENCY_Pos)
#define FLASH_ACR_LATENCY_1 (0x2U << FLASH_ACR_LATENCY_Pos)
#define FLASH_ACR_LATENCY_2 (0x4U << FLASH_ACR_LATENCY_Pos)

#define FLASH_SR_EOP_Msk (0x1UL << 0)
#define FLASH_SR_EOP FLASH_SR_EOP_Msk
#define FLASH_SR_OPERR_Msk (0x1UL << 1)
#define FLASH_SR_OPERR FLASH_SR_OPERR_Msk
#define FLASH_SR_PROGERR_Msk (0x1UL << 3)
#define FLASH_SR_PROGERR FLASH_SR_PROGERR_Msk
#define FLASH_SR_WRPERR_Msk (0x1UL << 4)
#define FLASH_SR_WRPERR FLASH_SR_WRPERR_Msk
#define FLASH_SR_PGAERR_Msk (0x1UL << 5)
#define FLASH_SR_PGAERR FLASH_SR_PGAERR_Msk
#define FLASH_SR_SIZERR_Msk (0x1UL << 6)
#define FLASH_SR_SIZERR FLASH_SR_SIZERR_Msk
#define FLASH_SR_PGSERR_Msk (0x1UL << 7)
#define FLASH_SR_PGSERR FLASH_SR_PGSERR_Msk
#define FLASH_SR_MISERR_Msk (0x1UL << 8)
#define FLASH_SR_MISERR FLASH_SR_MISERR_Msk
#define FLASH_SR_FASTERR_Msk (0x1UL << 9)
#define FLASH_SR_FASTERR FLASH_SR_FASTERR_Msk
#define FLASH_SR_RDERR_Msk (0x1UL << 14)
#define FLASH_SR_RDERR FLASH_SR_RDERR_Msk
#define FLASH_SR_OPTVERR_Msk (0x1UL << 15)
#define FLASH_SR_OPTVERR FLASH_SR_OPTVERR_Msk
#define FLASH_SR_BSY1_Msk (0x1UL << 16)
#define FLASH_SR_BSY1 FLASH_SR_BSY1_Msk
#define FLASH_SR_CFGBSY_Msk (0x1UL << 18)
#define FLASH_SR_CFGBSY FLASH_SR_CFGBSY_Msk

#define FLASH_CR_PG_Msk (0x1UL << 0)
#define FLASH_CR_PG FLASH_CR_PG_Msk
#define FLASH_CR_PER_Msk (0x1UL << 1)
#define FLASH_CR_PER FLASH_CR_PER_Msk
#define FLASH_CR_MER1_Msk (0x1UL << 2)
#define FLASH_CR_MER1 FLASH_CR_MER1_Msk
#define FLASH_CR_PNB_Pos (3U)
#define FLASH_CR_PNB_Msk (0x3FFUL << FLASH_CR_PNB_Pos)
#define FLASH_CR_PNB FLASH_CR_PNB_Msk
#define FLASH_CR_STRT_Msk (0x1UL << 16)
#define FLASH_CR_STRT FLASH_CR_STRT_Msk
#define FLASH_CR_OPTSTRT_Msk (0x1UL << 17)
#define FLASH_CR_OPTSTRT FLASH_CR_OPTSTRT_Msk
#define FLASH_CR_OBL_LAUNCH_Msk (0x1UL << 27)
#define FLASH_CR_OBL_LAUNCH FLASH_CR_OBL_LAUNCH_Msk
#define FLASH_CR_OPTLOCK_Msk (0x1UL << 30)
#define FLASH_CR_OPTLOCK FLASH_CR_OPTLOCK_Msk
#define FLASH_CR_LOCK_Msk (0x1UL << 31)
#define FLASH_CR_LOCK FLASH_CR_LOCK_Msk

#define FLASH_ECCR_ECCC_Msk (0x1UL << 30)
#define FLASH_ECCR_ECCC FLASH_ECCR_ECCC_Msk
#define FLASH_ECCR_ECCD_Msk (0x1UL << 31)
#define FLASH_ECCR_ECCD FLASH_ECCR_ECCD_Msk

#define FLASH_OPTR_RDP_Pos (0U)
#define FLASH_OPTR_RDP_Msk (0xFFUL << FLASH_OPTR_RDP_Pos)
#define FLASH_OPTR_RDP FLASH_OPTR_RDP_Msk

#define READ_REG(REG) ((REG))
#define SET_BIT(REG, BIT) ((REG) |= (BIT))
