#pragma once
// Register model of the G4 flash interface for the host tests: the FLASH block, the DBGMCU identifier and the flash-size register,
// with the CMSIS names that FLASHAdapterG4.h uses. SR and ECCR are write-one-to-clear, as on the device, so the adapter's flag
// clears are checked. The model does not run an operation: a test sets the raw state through .value to show a busy or faulted part.
#include <cstddef>
#include <cstdint>


// Write-one-to-clear: a store clears the bits it holds, and a read gives the flags.
struct W1CRegister {
	uint32_t value = 0;

	W1CRegister& operator=(uint32_t cleared) {
		value &= ~cleared;
		return *this;
	}

	operator uint32_t() const {
		return value;
	}
};


typedef struct {
	volatile uint32_t ACR;
	volatile uint32_t PDKEYR;
	volatile uint32_t KEYR;
	volatile uint32_t OPTKEYR;
	W1CRegister SR;
	volatile uint32_t CR;
	W1CRegister ECCR;
	volatile uint32_t RESERVED1;
	volatile uint32_t OPTR;
} FLASH_TypeDef;


typedef struct {
	volatile uint32_t IDCODE;
} DBGMCU_TypeDef;


inline FLASH_TypeDef FakeFlashRegisters{};
inline DBGMCU_TypeDef FakeDbgmcu{};
inline uint32_t FakeFlashSizeRegister = 0;


#define FLASH (&FakeFlashRegisters)
#define DBGMCU (&FakeDbgmcu)
#define FLASHSIZE_BASE (reinterpret_cast<uintptr_t>(&FakeFlashSizeRegister))

#define FLASH_BASE 0x08000000UL

#define FLASH_ACR_ICEN (1UL << 9)
#define FLASH_ACR_DCEN (1UL << 10)
#define FLASH_ACR_ICRST (1UL << 11)
#define FLASH_ACR_DCRST (1UL << 12)
#define FLASH_ACR_LATENCY (0xFU)
#define FLASH_ACR_LATENCY_4WS (0x00000004U)

#define FLASH_SR_EOP (1UL << 0)
#define FLASH_SR_OPERR (1UL << 1)
#define FLASH_SR_PROGERR (1UL << 3)
#define FLASH_SR_WRPERR (1UL << 4)
#define FLASH_SR_PGAERR (1UL << 5)
#define FLASH_SR_SIZERR (1UL << 6)
#define FLASH_SR_PGSERR (1UL << 7)
#define FLASH_SR_MISERR (1UL << 8)
#define FLASH_SR_FASTERR (1UL << 9)
#define FLASH_SR_RDERR (1UL << 14)
#define FLASH_SR_OPTVERR (1UL << 15)
#define FLASH_SR_BSY (1UL << 16)

#define FLASH_CR_PG (1UL << 0)
#define FLASH_CR_EOPIE (1U << 24)
#define FLASH_CR_ERRIE (1U << 25)
#define FLASH_CR_PER (1UL << 1)
#define FLASH_CR_MER1 (1UL << 2)
#define FLASH_CR_PNB_Pos 3
#define FLASH_CR_PNB_Msk (0x7FUL << FLASH_CR_PNB_Pos)
#define FLASH_CR_BKER (1UL << 11)
#define FLASH_CR_MER2 (1UL << 15)
#define FLASH_CR_STRT (1UL << 16)
#define FLASH_CR_OPTSTRT (1UL << 17)
#define FLASH_CR_OBL_LAUNCH (1UL << 27)
#define FLASH_CR_OPTLOCK (1UL << 30)
#define FLASH_CR_LOCK (1UL << 31)

#define FLASH_OPTR_RDP (0xFFUL)
#define FLASH_OPTR_RDP_Pos 0
#define FLASH_OPTR_DBANK (1UL << 22)

#define FLASH_ECCR_ECCD (1UL << 31)
#define FLASH_ECCR_ECCD2 (1UL << 29)
#define FLASH_ECCR_ECCC (1UL << 30)
#define FLASH_ECCR_ECCC2 (1UL << 28)

#define READ_REG(REG) ((REG))
#define SET_BIT(REG, BIT) ((REG) |= (BIT))
