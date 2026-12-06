#pragma once
// Register model of the STM32F411 FLASH interface for the host tests: the FLASH block with the CMSIS field names, and the vendor
// names and bit values that FLASHAdapterF4.h uses (stm32f411xe.h). Plain memory, except SR: its error flags are write-one-to-clear,
// as on the device, so the adapter's flag clears are checked. The model runs no operation; a test sets the raw state through .value.
#include <cstdint>
#include <SimTick.h>


// Write-one-to-clear: a store clears the flags it holds, and a read gives them. The flags are EOP, OPERR, WRPERR, PGAERR, PGPERR and
// PGSERR (bits 0, 1 and 4 to 7); BSY is read-only and is not cleared by a store. A helper of the model, not a vendor name.
struct FlashStatusModel {
	static constexpr uint32_t ClearableMask = 0xF3U;

	uint32_t value = 0;

	FlashStatusModel& operator=(uint32_t written) {
		value &= ~(written & ClearableMask);
		return *this;
	}

	// A read-modify-write: the value read, with bits set, is written back, so the flags read as 1 are cleared as on the device.
	FlashStatusModel& operator|=(uint32_t bits) {
		return *this = (value | bits);
	}

	// A read of the flag advances the host clock one step, as a read of a peripheral flag does in the other F4 models, so a wait loop
	// that polls the flag ends after its timeout.
	operator uint32_t() const {
		SimStepTick();
		return value;
	}
};


typedef struct {
	volatile uint32_t ACR;
	volatile uint32_t KEYR;
	volatile uint32_t OPTKEYR;
	FlashStatusModel SR;
	volatile uint32_t CR;
	volatile uint32_t OPTCR;
	volatile uint32_t OPTCR1;
} FLASH_TypeDef;


inline FLASH_TypeDef FakeFlashRegisters{};


#define FLASH (&FakeFlashRegisters)

#define FLASH_BASE 0x08000000U

#define FLASH_SR_EOP_Msk (0x1U << 0)
#define FLASH_SR_EOP FLASH_SR_EOP_Msk
#define FLASH_SR_OPERR_Msk (0x1U << 1)
#define FLASH_SR_OPERR FLASH_SR_OPERR_Msk
#define FLASH_SR_WRPERR_Msk (0x1U << 4)
#define FLASH_SR_WRPERR FLASH_SR_WRPERR_Msk
#define FLASH_SR_PGAERR_Msk (0x1U << 5)
#define FLASH_SR_PGAERR FLASH_SR_PGAERR_Msk
#define FLASH_SR_PGPERR_Msk (0x1U << 6)
#define FLASH_SR_PGPERR FLASH_SR_PGPERR_Msk
#define FLASH_SR_PGSERR_Msk (0x1U << 7)
#define FLASH_SR_PGSERR FLASH_SR_PGSERR_Msk
#define FLASH_SR_BSY_Msk (0x1U << 16)
#define FLASH_SR_BSY FLASH_SR_BSY_Msk

#define FLASH_CR_PG_Msk (0x1U << 0)
#define FLASH_CR_PG FLASH_CR_PG_Msk
#define FLASH_CR_SER_Msk (0x1U << 1)
#define FLASH_CR_SER FLASH_CR_SER_Msk
#define FLASH_CR_MER_Msk (0x1U << 2)
#define FLASH_CR_MER FLASH_CR_MER_Msk
#define FLASH_CR_SNB_Pos (3U)
#define FLASH_CR_SNB_Msk (0x1FU << FLASH_CR_SNB_Pos)
#define FLASH_CR_SNB FLASH_CR_SNB_Msk
#define FLASH_CR_PSIZE_Pos (8U)
#define FLASH_CR_PSIZE_Msk (0x3U << FLASH_CR_PSIZE_Pos)
#define FLASH_CR_PSIZE FLASH_CR_PSIZE_Msk
#define FLASH_CR_STRT_Msk (0x1U << 16)
#define FLASH_CR_STRT FLASH_CR_STRT_Msk
#define FLASH_CR_LOCK_Msk (0x1U << 31)
#define FLASH_CR_LOCK FLASH_CR_LOCK_Msk
#define FLASH_CR_EOPIE_Pos (24U)
#define FLASH_CR_EOPIE (0x1U << FLASH_CR_EOPIE_Pos)
#define FLASH_CR_ERRIE_Pos (25U)
#define FLASH_CR_ERRIE (0x1U << FLASH_CR_ERRIE_Pos)

#define FLASH_OPTCR_OPTLOCK_Msk (0x1U << 0)
#define FLASH_OPTCR_OPTLOCK FLASH_OPTCR_OPTLOCK_Msk
#define FLASH_OPTCR_OPTSTRT_Msk (0x1U << 1)
#define FLASH_OPTCR_OPTSTRT FLASH_OPTCR_OPTSTRT_Msk

#define READ_REG(REG) ((REG))
#define SET_BIT(REG, BIT) ((REG) |= (BIT))
