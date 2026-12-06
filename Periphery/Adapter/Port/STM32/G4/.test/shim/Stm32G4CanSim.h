#pragma once
// Register model of the G4 FDCAN for the host tests (RM0440 section 44). It has the FDCAN_GlobalTypeDef fields, the CMSIS bit
// positions, the RCC clock bit and the message RAM that CANAdapterG4.h reaches, and nothing else. Two behaviours are modelled:
//   - the registers hold the value written, so the adapter's handshakes complete: INIT and CCE are read back as written, the
//     clock stop acknowledge (CSA) stays clear, and the Tx FIFO reads as empty (TFFL = 3) until a test changes it;
//   - the message RAM is three instance blocks of 0x350 bytes in one host array. SRAMCAN_BASE is its address, and FDCAN1 and
//     FDCAN2 point at the register models, so the adapter places FDCAN2 at the second block, as the hardware does.
// The clock comes from RCC->APB1ENR1 (the FDCANEN bit), which a test clears to make the clock check fail.
#include <System/System.h>
#include <cstdint>


// CCCR bits.
#define FDCAN_CCCR_INIT_Pos     (0U)
#define FDCAN_CCCR_CCE_Pos      (1U)
#define FDCAN_CCCR_ASM_Pos      (2U)
#define FDCAN_CCCR_CSA_Pos      (3U)
#define FDCAN_CCCR_CSR_Pos      (4U)
#define FDCAN_CCCR_MON_Pos      (5U)
#define FDCAN_CCCR_DAR_Pos      (6U)
#define FDCAN_CCCR_TEST_Pos     (7U)
#define FDCAN_CCCR_FDOE_Pos     (8U)
#define FDCAN_CCCR_BRSE_Pos     (9U)
#define FDCAN_CCCR_NISO_Pos     (15U)
#define FDCAN_CCCR_INIT         (1U << FDCAN_CCCR_INIT_Pos)
#define FDCAN_CCCR_CCE          (1U << FDCAN_CCCR_CCE_Pos)
#define FDCAN_CCCR_ASM          (1U << FDCAN_CCCR_ASM_Pos)
#define FDCAN_CCCR_CSA          (1U << FDCAN_CCCR_CSA_Pos)
#define FDCAN_CCCR_CSR          (1U << FDCAN_CCCR_CSR_Pos)
#define FDCAN_CCCR_MON          (1U << FDCAN_CCCR_MON_Pos)
#define FDCAN_CCCR_DAR          (1U << FDCAN_CCCR_DAR_Pos)
#define FDCAN_CCCR_TEST         (1U << FDCAN_CCCR_TEST_Pos)
#define FDCAN_CCCR_FDOE         (1U << FDCAN_CCCR_FDOE_Pos)
#define FDCAN_CCCR_BRSE         (1U << FDCAN_CCCR_BRSE_Pos)
#define FDCAN_CCCR_NISO         (1U << FDCAN_CCCR_NISO_Pos)

// TEST bit.
#define FDCAN_TEST_LBCK_Pos     (4U)
#define FDCAN_TEST_LBCK         (1U << FDCAN_TEST_LBCK_Pos)

// DBTP, NBTP and TDCR fields.
#define FDCAN_DBTP_DSJW_Pos     (0U)
#define FDCAN_DBTP_DTSEG2_Pos   (4U)
#define FDCAN_DBTP_DTSEG1_Pos   (8U)
#define FDCAN_DBTP_DBRP_Pos     (16U)
#define FDCAN_DBTP_TDC          (1U << 23)
#define FDCAN_NBTP_NTSEG2_Pos   (0U)
#define FDCAN_NBTP_NTSEG1_Pos   (8U)
#define FDCAN_NBTP_NBRP_Pos     (16U)
#define FDCAN_NBTP_NSJW_Pos     (25U)
#define FDCAN_TDCR_TDCO_Pos     (8U)

// TSCC, ECR and PSR fields.
#define FDCAN_TSCC_TSS_Pos      (0U)
#define FDCAN_TSCC_TSS          (0x3U << FDCAN_TSCC_TSS_Pos)
#define FDCAN_ECR_TEC_Pos       (0U)
#define FDCAN_ECR_TEC_Msk       (0xFFU << FDCAN_ECR_TEC_Pos)
#define FDCAN_ECR_REC_Pos       (8U)
#define FDCAN_ECR_REC_Msk       (0x7FU << FDCAN_ECR_REC_Pos)
#define FDCAN_PSR_LEC_Msk       (0x7U)
#define FDCAN_PSR_EP            (1U << 5)
#define FDCAN_PSR_BO            (1U << 7)
#define FDCAN_PSR_DLEC_Pos      (8U)
#define FDCAN_PSR_DLEC_Msk      (0x7U << FDCAN_PSR_DLEC_Pos)

// IR and IE bits, the same positions in both registers.
#define FDCAN_IR_RF0N           (1U << 0)
#define FDCAN_IR_RF0L           (1U << 2)
#define FDCAN_IR_TFE            (1U << 9)
#define FDCAN_IR_TEFN           (1U << 10)
#define FDCAN_IR_EP             (1U << 17)
#define FDCAN_IR_EW             (1U << 18)
#define FDCAN_IR_BO             (1U << 19)
#define FDCAN_IR_PEA            (1U << 21)
#define FDCAN_IR_PED            (1U << 22)
#define FDCAN_IE_RF0NE          (1U << 0)
#define FDCAN_IE_RF0LE          (1U << 2)
#define FDCAN_IE_TFEE           (1U << 9)
#define FDCAN_IE_TEFNE          (1U << 10)
#define FDCAN_IE_EPE            (1U << 17)
#define FDCAN_IE_EWE            (1U << 18)
#define FDCAN_IE_BOE            (1U << 19)
#define FDCAN_IE_PEAE           (1U << 21)
#define FDCAN_IE_PEDE           (1U << 22)

// Interrupt line select and enable.
#define FDCAN_ILS_RXFIFO1       (1U << 1)
#define FDCAN_ILS_SMSG          (1U << 2)
#define FDCAN_ILS_TFERR         (1U << 3)
#define FDCAN_ILS_MISC          (1U << 4)
#define FDCAN_ILS_BERR          (1U << 5)
#define FDCAN_ILS_PERR          (1U << 6)
#define FDCAN_ILE_EINT0         (1U << 0)
#define FDCAN_ILE_EINT1         (1U << 1)

// Global filter configuration.
#define FDCAN_RXGFC_RRFE        (1U << 0)
#define FDCAN_RXGFC_RRFS        (1U << 1)
#define FDCAN_RXGFC_ANFE_Pos    (2U)
#define FDCAN_RXGFC_ANFS_Pos    (4U)
#define FDCAN_RXGFC_F0OM        (1U << 9)
#define FDCAN_RXGFC_LSS_Pos     (16U)
#define FDCAN_RXGFC_LSE_Pos     (24U)
#define FDCAN_RXGFC_ANFE_Msk    (0x3U << FDCAN_RXGFC_ANFE_Pos)
#define FDCAN_RXGFC_ANFS_Msk    (0x3U << FDCAN_RXGFC_ANFS_Pos)
#define FDCAN_RXGFC_ANFE        FDCAN_RXGFC_ANFE_Msk
#define FDCAN_RXGFC_ANFS        FDCAN_RXGFC_ANFS_Msk
#define FDCAN_RXGFC_LSS         (0x1FU << FDCAN_RXGFC_LSS_Pos)
#define FDCAN_RXGFC_LSE         (0xFU << FDCAN_RXGFC_LSE_Pos)

// FIFO, Tx queue and Tx event status fields.
#define FDCAN_RXF0S_F0FL_Msk    (0xFU)
#define FDCAN_RXF0S_F0GI_Pos    (8U)
#define FDCAN_RXF0S_F0GI_Msk    (0x3U << FDCAN_RXF0S_F0GI_Pos)
#define FDCAN_TXBC_TFQM         (1U << 24)
#define FDCAN_TXFQS_TFFL_Msk    (0x7U)
#define FDCAN_TXFQS_TFQPI_Pos   (16U)
#define FDCAN_TXFQS_TFQPI_Msk   (0x3U << FDCAN_TXFQS_TFQPI_Pos)
#define FDCAN_TXEFS_EFFL_Msk    (0x7U)
#define FDCAN_TXEFS_EFGI_Pos    (8U)
#define FDCAN_TXEFS_EFGI_Msk    (0x3U << FDCAN_TXEFS_EFGI_Pos)

// The bus clock enable bit of the FDCAN controller.
#define LL_APB1_GRP1_PERIPH_FDCAN (1U << 25)


// The register block, with the members the adapter reads or writes. The vendor layout has the same member names.
struct FDCAN_GlobalTypeDef {
	uint32 DBTP = 0;
	uint32 TEST = 0;
	uint32 CCCR = 0;
	uint32 NBTP = 0;
	uint32 TSCC = 0;
	uint32 ECR = 0;
	uint32 PSR = 0;
	uint32 TDCR = 0;
	uint32 IR = 0;
	uint32 IE = 0;
	uint32 ILS = 0;
	uint32 ILE = 0;
	uint32 RXGFC = 0;
	uint32 RXF0S = 0;
	uint32 RXF0A = 0;
	uint32 TXBC = 0;
	uint32 TXFQS = 0;
	uint32 TXBAR = 0;
	uint32 TXBCR = 0;
	uint32 TXEFS = 0;
	uint32 TXEFA = 0;

	// Back to the reset values. The Tx FIFO is empty, so TFFL reads as 3.
	void Reset() {
		*this = FDCAN_GlobalTypeDef{};
		TXFQS = 3;
	}
};


// The three instance blocks of the message RAM, one after the other, at the offsets of the adapter's layout.
#define FDCAN_SIM_RAM_INSTANCE_SIZE (0x350U)
#define FDCAN_SIM_RAM_INSTANCES     (3U)
#define FDCAN_SIM_RAM_SIZE          (FDCAN_SIM_RAM_INSTANCE_SIZE * FDCAN_SIM_RAM_INSTANCES)

alignas(4) inline uint8 simFdcanMessageRam[FDCAN_SIM_RAM_SIZE] = {};
inline FDCAN_GlobalTypeDef simFdcan1;
inline FDCAN_GlobalTypeDef simFdcan2;
inline uint32 simRccApb1Enr1 = LL_APB1_GRP1_PERIPH_FDCAN;
inline uint32 simPrimask = 0;

#define SRAMCAN_BASE (reinterpret_cast<std::uintptr_t>(simFdcanMessageRam))
#define FDCAN1       (&simFdcan1)
#define FDCAN2       (&simFdcan2)

#define MODIFY_REG(REG, CLEARMASK, SETMASK) ((REG) = (((REG) & ~(CLEARMASK)) | (SETMASK)))


inline uint32 LL_APB1_GRP1_IsEnabledClock(uint32 Periphs) {
	return ((simRccApb1Enr1 & Periphs) == Periphs) ? 1U : 0U;
}


// The interrupt mask of the CMSIS core, as the adapter uses it around the status update.
inline uint32 __get_PRIMASK() {
	return simPrimask;
}


inline void __set_PRIMASK(uint32 value) {
	simPrimask = value;
}


inline void __disable_irq() {
	simPrimask = 1;
}


// The data synchronisation barrier of the CMSIS core. The host has no bus to order, so it does nothing.
inline void __DSB() {
}
