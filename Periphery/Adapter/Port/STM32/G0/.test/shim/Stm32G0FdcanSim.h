#pragma once
// Register model of the G0 FDCAN1 for the host tests (RM0444, the FDCAN section). It has the CMSIS names of the registers and
// bits that CANAdapterG0.h reaches, the bus clock check and the PRIMASK intrinsics, and nothing else. The bit positions are the
// model's own, except INIT, CCE, CSA and CSR, which follow the device. The controller answers at once: INIT and CSA follow the
// writes, and the transmit FIFO reports three free slots. The message RAM is a host array, and SRAMCAN_BASE points at it, so a
// test can check the bytes that the adapter leaves alone.
#include <System/System.h>
#include <SimTick.h>
#include <cstdint>


// CCCR bits.
#define FDCAN_CCCR_INIT     (1U << 0)
#define FDCAN_CCCR_CCE      (1U << 1)
#define FDCAN_CCCR_ASM      (1U << 2)
#define FDCAN_CCCR_CSA      (1U << 3)
#define FDCAN_CCCR_CSR      (1U << 4)
#define FDCAN_CCCR_MON      (1U << 5)
#define FDCAN_CCCR_DAR      (1U << 6)
#define FDCAN_CCCR_TEST     (1U << 7)
#define FDCAN_CCCR_FDOE     (1U << 8)
#define FDCAN_CCCR_BRSE     (1U << 9)
#define FDCAN_CCCR_NISO     (1U << 10)

// IE and IR bits.
#define FDCAN_IE_RF0NE      (1U << 0)
#define FDCAN_IE_RF0LE      (1U << 1)
#define FDCAN_IE_TEFNE      (1U << 2)
#define FDCAN_IE_TFEE       (1U << 3)
#define FDCAN_IE_EWE        (1U << 4)
#define FDCAN_IE_EPE        (1U << 5)
#define FDCAN_IE_BOE        (1U << 6)
#define FDCAN_IE_PEAE       (1U << 7)
#define FDCAN_IE_PEDE       (1U << 8)
#define FDCAN_IR_RF0N       (1U << 0)
#define FDCAN_IR_RF0L       (1U << 1)
#define FDCAN_IR_TEFN       (1U << 2)
#define FDCAN_IR_TFE        (1U << 3)
#define FDCAN_IR_EW         (1U << 4)
#define FDCAN_IR_EP         (1U << 5)
#define FDCAN_IR_BO         (1U << 6)
#define FDCAN_IR_PEA        (1U << 7)
#define FDCAN_IR_PED        (1U << 8)

// ILS and ILE bits.
#define FDCAN_ILS_RXFIFO1   (1U << 0)
#define FDCAN_ILS_SMSG      (1U << 1)
#define FDCAN_ILS_TFERR     (1U << 2)
#define FDCAN_ILS_MISC      (1U << 3)
#define FDCAN_ILS_BERR      (1U << 4)
#define FDCAN_ILS_PERR      (1U << 5)
#define FDCAN_ILE_EINT0     (1U << 0)
#define FDCAN_ILE_EINT1     (1U << 1)

// PSR, ECR, NBTP, DBTP, TXFQS, TXEFS, RXF0S, TXBC, TSCC, TDCR, TEST and RXGFC fields.
#define FDCAN_PSR_LEC_Msk       0x00000007U
#define FDCAN_PSR_EP            (1U << 5)
#define FDCAN_PSR_BO            (1U << 7)
#define FDCAN_PSR_DLEC_Pos      8U
#define FDCAN_PSR_DLEC_Msk      (0x7U << FDCAN_PSR_DLEC_Pos)
#define FDCAN_ECR_TEC_Pos       0U
#define FDCAN_ECR_TEC_Msk       (0xFFU << FDCAN_ECR_TEC_Pos)
#define FDCAN_ECR_REC_Pos       8U
#define FDCAN_ECR_REC_Msk       (0x7FU << FDCAN_ECR_REC_Pos)
#define FDCAN_NBTP_NTSEG2_Pos   0U
#define FDCAN_NBTP_NTSEG1_Pos   8U
#define FDCAN_NBTP_NBRP_Pos     16U
#define FDCAN_NBTP_NSJW_Pos     25U
#define FDCAN_DBTP_DSJW_Pos     0U
#define FDCAN_DBTP_DTSEG2_Pos   4U
#define FDCAN_DBTP_DTSEG1_Pos   8U
#define FDCAN_DBTP_DBRP_Pos     16U
#define FDCAN_DBTP_TDC          (1U << 23)
#define FDCAN_TXFQS_TFFL_Msk    0x00000007U
#define FDCAN_TXFQS_TFQPI_Pos   16U
#define FDCAN_TXFQS_TFQPI_Msk   (0x1FU << FDCAN_TXFQS_TFQPI_Pos)
#define FDCAN_TXEFS_EFFL_Msk    0x00000007U
#define FDCAN_TXEFS_EFGI_Pos    8U
#define FDCAN_TXEFS_EFGI_Msk    (0x1FU << FDCAN_TXEFS_EFGI_Pos)
#define FDCAN_RXF0S_F0FL_Msk    0x0000007FU
#define FDCAN_RXF0S_F0GI_Pos    8U
#define FDCAN_RXF0S_F0GI_Msk    (0x3FU << FDCAN_RXF0S_F0GI_Pos)
#define FDCAN_TXBC_TFQM         (1U << 24)
#define FDCAN_TSCC_TSS_Pos      16U
#define FDCAN_TSCC_TSS          (0x3U << FDCAN_TSCC_TSS_Pos)
#define FDCAN_TDCR_TDCO_Pos     8U
#define FDCAN_TEST_LBCK         (1U << 4)
#define FDCAN_RXGFC_RRFE        (1U << 0)
#define FDCAN_RXGFC_RRFS        (1U << 1)
#define FDCAN_RXGFC_F0OM        (1U << 2)
#define FDCAN_RXGFC_LSS_Pos     8U
#define FDCAN_RXGFC_LSS         (0x1FU << FDCAN_RXGFC_LSS_Pos)
#define FDCAN_RXGFC_LSE_Pos     16U
#define FDCAN_RXGFC_LSE         (0xFU << FDCAN_RXGFC_LSE_Pos)
#define FDCAN_RXGFC_ANFS_Pos    24U
#define FDCAN_RXGFC_ANFS        (0x3U << FDCAN_RXGFC_ANFS_Pos)
#define FDCAN_RXGFC_ANFE_Pos    26U
#define FDCAN_RXGFC_ANFE        (0x3U << FDCAN_RXGFC_ANFE_Pos)

// The bus clock enable of the FDCAN and the simulated clock gate.
#define LL_APB1_GRP1_PERIPH_FDCAN   (1U << 25)
inline bool simFdcanClockEnabled = true;

inline uint32 LL_APB1_GRP1_IsEnabledClock(uint32 periph) {
	return (periph == LL_APB1_GRP1_PERIPH_FDCAN && simFdcanClockEnabled) ? 1U : 0U;
}


// The registers. Reset values: TXFQS reports three free transmit slots, so a stop finds the FIFO empty.
struct FDCAN_GlobalTypeDef {
	uint32 CCCR = 0;
	uint32 NBTP = 0;
	uint32 DBTP = 0;
	uint32 TEST = 0;
	uint32 RXGFC = 0;
	uint32 TXBC = 0;
	uint32 TXFQS = 3U;
	uint32 TXEFS = 0;
	uint32 TXBAR = 0;
	uint32 TXBCR = 0;
	uint32 TXEFA = 0;
	uint32 RXF0S = 0;
	uint32 RXF0A = 0;
	uint32 IR = 0;
	uint32 IE = 0;
	uint32 ILS = 0;
	uint32 ILE = 0;
	uint32 PSR = 0;
	uint32 ECR = 0;
	uint32 TSCC = 0;
	uint32 TDCR = 0;
};


// Message RAM: three instances of 0x350 bytes, as the adapter lays them out. SRAMCAN_BASE is the address of the first byte.
alignas(4) inline uint8 simMessageRam[3U * 0x350U] = {};
#define SRAMCAN_BASE (reinterpret_cast<std::uintptr_t>(simMessageRam))

inline FDCAN_GlobalTypeDef simFdcan1;
#define FDCAN1 (&simFdcan1)


// The PRIMASK intrinsics of the host: the mask is a plain variable.
inline uint32 simPrimask = 0;
inline uint32 __get_PRIMASK() {
	return simPrimask;
}
inline void __set_PRIMASK(uint32 value) {
	simPrimask = value;
}
inline void __disable_irq() {
	simPrimask = 1U;
}

// The barrier of the host is a no-op. MODIFY_REG is the CMSIS read-modify-write macro.
inline void __DSB() { }
#define MODIFY_REG(REG, CLEARMASK, SETMASK) ((REG) = (((REG) & ~(CLEARMASK)) | (SETMASK)))
