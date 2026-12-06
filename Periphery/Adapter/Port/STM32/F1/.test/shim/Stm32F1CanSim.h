#pragma once
// Register model of the F1 bxCAN controller for the host tests (RM0008 section 24.9). It has the CAN_TypeDef fields, the
// CMSIS bit positions and the RCC clock bits that CANAdapterF1.h reaches, and nothing else. The register map is the one the
// F4 bxCAN has. Two registers behave as the hardware does for the parts the tests use:
//   - MCR: writing INRQ sets INAK in MSR at once, clearing INRQ clears it, so the adapter's init-mode handshake completes.
//   - RF0R: writing RFOM0 releases the FIFO 0 head, so FMP0 counts down; FOVR0 and FULL0 are cleared by writing 1.
// The model keeps one pending frame in FIFO 0. A test queues a frame with CanSimQueueFrame(), which sets FMP0 to 1 and fills
// the mailbox, as the hardware does when a frame passes a filter. The FIFO is one deep here, so a test queues one frame at
// a time.
#include <System/System.h>


// MCR bits.
#define CAN_MCR_INRQ         (1U << 0)
#define CAN_MCR_SLEEP        (1U << 1)
#define CAN_MCR_RFLM         (1U << 3)
#define CAN_MCR_NART         (1U << 4)
#define CAN_MCR_ABOM         (1U << 6)

// MSR bits.
#define CAN_MSR_INAK         (1U << 0)
#define CAN_MSR_SLAK         (1U << 1)
#define CAN_MSR_ERRI         (1U << 2)

// TSR bits: the request, success, arbitration, error and abort bits of the three mailboxes, and the empty flags.
#define CAN_TSR_RQCP0        (1U << 0)
#define CAN_TSR_TXOK0        (1U << 1)
#define CAN_TSR_ALST0        (1U << 2)
#define CAN_TSR_TERR0        (1U << 3)
#define CAN_TSR_ABRQ0        (1U << 7)
#define CAN_TSR_RQCP1        (1U << 8)
#define CAN_TSR_TXOK1        (1U << 9)
#define CAN_TSR_ALST1        (1U << 10)
#define CAN_TSR_TERR1        (1U << 11)
#define CAN_TSR_ABRQ1        (1U << 15)
#define CAN_TSR_RQCP2        (1U << 16)
#define CAN_TSR_TXOK2        (1U << 17)
#define CAN_TSR_ALST2        (1U << 18)
#define CAN_TSR_TERR2        (1U << 19)
#define CAN_TSR_ABRQ2        (1U << 23)
#define CAN_TSR_TME0         (1U << 26)
#define CAN_TSR_TME1         (1U << 27)
#define CAN_TSR_TME2         (1U << 28)
#define CAN_TSR_TME          (CAN_TSR_TME0 | CAN_TSR_TME1 | CAN_TSR_TME2)

// RF0R and RF1R bits.
#define CAN_RF0R_FMP0        (3U << 0)
#define CAN_RF0R_FULL0       (1U << 3)
#define CAN_RF0R_FOVR0       (1U << 4)
#define CAN_RF0R_RFOM0       (1U << 5)
#define CAN_RF1R_FMP1        (3U << 0)
#define CAN_RF1R_FULL1       (1U << 3)
#define CAN_RF1R_FOVR1       (1U << 4)
#define CAN_RF1R_RFOM1       (1U << 5)

// IER bits.
#define CAN_IER_TMEIE        (1U << 0)
#define CAN_IER_FMPIE0       (1U << 1)
#define CAN_IER_FFIE0        (1U << 2)
#define CAN_IER_FOVIE0       (1U << 3)
#define CAN_IER_FMPIE1       (1U << 4)
#define CAN_IER_FFIE1        (1U << 5)
#define CAN_IER_FOVIE1       (1U << 6)
#define CAN_IER_EWGIE        (1U << 8)
#define CAN_IER_EPVIE        (1U << 9)
#define CAN_IER_BOFIE        (1U << 10)
#define CAN_IER_LECIE        (1U << 11)
#define CAN_IER_ERRIE        (1U << 15)

// ESR bits.
#define CAN_ESR_EWGF         (1U << 0)
#define CAN_ESR_EPVF         (1U << 1)
#define CAN_ESR_BOFF         (1U << 2)
#define CAN_ESR_LEC_Pos      4U
#define CAN_ESR_LEC          (7U << CAN_ESR_LEC_Pos)
#define CAN_ESR_REC_Pos      24U
#define CAN_ESR_REC          (0xFFU << CAN_ESR_REC_Pos)
#define CAN_ESR_TEC_Pos      16U
#define CAN_ESR_TEC          (0xFFU << CAN_ESR_TEC_Pos)

// BTR bits.
#define CAN_BTR_SJW_Pos      24U
#define CAN_BTR_TS1_Pos      16U
#define CAN_BTR_TS2_Pos      20U
#define CAN_BTR_LBKM         (1U << 30)
#define CAN_BTR_SILM         (1U << 31)

// FMR bits.
#define CAN_FMR_FINIT        (1U << 0)
#define CAN_FMR_CAN2SB_Pos   8U
#define CAN_FMR_CAN2SB       (0x3FU << CAN_FMR_CAN2SB_Pos)

// Mailbox identifier and data words. TIxR/RIxR: IDE bit 2, RTR bit 1, EXID at bit 3, STID at bit 21. TDTxR/RDTxR: DLC in
// bits 0 to 3, TIME in bits 16 to 31.
#define CAN_TI0R_TXRQ       (1U << 0)
#define CAN_TI0R_RTR        (1U << 1)
#define CAN_TI0R_IDE        (1U << 2)
#define CAN_TI0R_EXID_Pos   3U
#define CAN_TI0R_STID_Pos   21U
#define CAN_RI0R_RTR        CAN_TI0R_RTR
#define CAN_RI0R_IDE        CAN_TI0R_IDE
#define CAN_RI0R_EXID_Pos   CAN_TI0R_EXID_Pos
#define CAN_RI0R_STID_Pos   CAN_TI0R_STID_Pos
#define CAN_TDT0R_DLC        (0xFU << 0)
#define CAN_RDT0R_DLC        (0xFU << 0)
#define CAN_RDT0R_TIME_Pos   16U
#define CAN_RDT0R_TIME       (0xFFFFU << CAN_RDT0R_TIME_Pos)

// RCC clock bits. CAN2EN exists on the connectivity line only, and the adapter reads it only where CAN2 is defined.
#define RCC_APB1ENR_USBEN    (1U << 23)
#define RCC_APB1ENR_CAN1EN   (1U << 25)
#define RCC_APB1ENR_CAN2EN   (1U << 26)


// When set, a request for sleep mode is never acknowledged, so SLAK stays clear and a wait on it times out.
inline bool simSleepAcknowledgeStuck = false;


// MSR is read by the wait loops, and each read is one step of the model clock, so a wait ends after its timeout in polls (see
// SimTick.h). The bits are plain values otherwise.
struct CanSimMsr {
	uint32 value = 0;

	CanSimMsr &operator=(uint32 written) {
		value = written;
		return *this;
	}

	CanSimMsr &operator|=(uint32 bits) {
		value |= bits;
		return *this;
	}

	operator uint32() const {
		SimStepTick();
		return value;
	}
};


// A register that changes state when it is written. MCR drives the INAK bit of MSR, and a sleep request with INRQ clear drives
// SLAK, which the hardware sets once the controller is asleep.
struct CanSimMcr {
	uint32 value = 0;
	CanSimMsr *msr = nullptr;

	CanSimMcr &operator=(uint32 written) {
		value = written;
		if (msr != nullptr) {
			*msr = (*msr & ~(CAN_MSR_INAK | CAN_MSR_SLAK)) | ((written & CAN_MCR_INRQ) != 0 ? CAN_MSR_INAK : 0U);
			if ((written & CAN_MCR_INRQ) == 0 && (written & CAN_MCR_SLEEP) != 0 && !simSleepAcknowledgeStuck) {
				*msr |= CAN_MSR_SLAK;
			}
		}
		return *this;
	}

	CanSimMcr &operator&=(uint32 mask) {
		return *this = (value & mask);
	}

	CanSimMcr &operator|=(uint32 bits) {
		return *this = (value | bits);
	}

	operator uint32() const {
		return value;
	}
};


// TSR: the empty flags TME0 to TME2 are read-only, so a write leaves them as they are. The other bits take the written value.
struct CanSimTsr {
	uint32 value = CAN_TSR_TME;

	CanSimTsr &operator=(uint32 written) {
		value = (value & CAN_TSR_TME) | (written & ~CAN_TSR_TME);
		return *this;
	}

	operator uint32() const {
		return value;
	}
};


// RF0R: a write of RFOM0 releases the head of FIFO 0, and a write of 1 to FOVR0 or FULL0 clears that flag.
struct CanSimRf0r {
	uint32 value = 0;

	CanSimRf0r &operator=(uint32 written) {
		if ((written & CAN_RF0R_RFOM0) != 0 && (value & CAN_RF0R_FMP0) != 0) {
			value = (value & ~CAN_RF0R_FMP0) | ((value & CAN_RF0R_FMP0) - 1U);
		}

		value &= ~(written & (CAN_RF0R_FOVR0 | CAN_RF0R_FULL0));
		return *this;
	}

	CanSimRf0r &operator=(const CanSimRf0r &other) {
		value = other.value;
		return *this;
	}

	CanSimRf0r &operator&=(uint32 mask) {
		value &= mask;
		return *this;
	}

	CanSimRf0r &operator|=(uint32 bits) {
		value |= bits;
		return *this;
	}

	operator uint32() const {
		return value;
	}
};


struct CAN_TxMailBox_TypeDef {
	uint32 TIR = 0;
	uint32 TDTR = 0;
	uint32 TDLR = 0;
	uint32 TDHR = 0;
};


struct CAN_FIFOMailBox_TypeDef {
	uint32 RIR = 0;
	uint32 RDTR = 0;
	uint32 RDLR = 0;
	uint32 RDHR = 0;
};


struct CAN_FilterRegister_TypeDef {
	uint32 FR1 = 0;
	uint32 FR2 = 0;
};


struct CAN_TypeDef {
	CanSimMcr MCR;
	CanSimMsr MSR;
	CanSimTsr TSR;
	CanSimRf0r RF0R;
	uint32 RF1R = 0;
	uint32 IER = 0;
	uint32 ESR = 0;
	uint32 BTR = 0;
	uint32 FMR = 0;
	uint32 FM1R = 0;
	uint32 FS1R = 0;
	uint32 FFA1R = 0;
	uint32 FA1R = 0;
	CAN_TxMailBox_TypeDef sTxMailBox[3];
	CAN_FIFOMailBox_TypeDef sFIFOMailBox[2];
	CAN_FilterRegister_TypeDef sFilterRegister[28];

	CAN_TypeDef() {
		MCR.msr = &MSR;
	}


	// Back to the reset values. The MCR link to MSR is kept.
	void Reset() {
		MCR.value = 0;
		MSR = 0;
		TSR.value = CAN_TSR_TME;
		RF0R.value = 0;
		RF1R = 0;
		IER = 0;
		ESR = 0;
		BTR = 0;
		FMR = 0;
		FM1R = 0;
		FS1R = 0;
		FFA1R = 0;
		FA1R = 0;
		sTxMailBox[0] = CAN_TxMailBox_TypeDef();
		sTxMailBox[1] = CAN_TxMailBox_TypeDef();
		sTxMailBox[2] = CAN_TxMailBox_TypeDef();
		sFIFOMailBox[0] = CAN_FIFOMailBox_TypeDef();
		sFIFOMailBox[1] = CAN_FIFOMailBox_TypeDef();
	}

	CAN_TypeDef(const CAN_TypeDef &) = delete;
	CAN_TypeDef &operator=(const CAN_TypeDef &) = delete;
};


struct RCC_TypeDef {
	uint32 APB1ENR = 0;
};


inline CAN_TypeDef simCan1;
inline RCC_TypeDef simRcc;
inline uint32 simPrimask = 0;

#define CAN1 (&simCan1)
#define RCC (&simRcc)
// The USB peripheral, present on the part for the shared-SRAM check of SharedSramF1.h. Only its presence is used, so the pointer
// is never dereferenced: the USB clock is the RCC bit above.
inline int simUsbPresence = 0;
#define USB (&simUsbPresence)


// The interrupt mask register of the CMSIS core, as the adapter uses it around the status update.
inline uint32 __get_PRIMASK() {
	return simPrimask;
}


inline void __set_PRIMASK(uint32 value) {
	simPrimask = value;
}


inline void __disable_irq() {
	simPrimask = 1;
}


// Queues one frame in FIFO 0: FMP0 becomes 1 and the mailbox holds the identifier, the DLC and the data words.
inline void CanSimQueueFrame(uint32 stdId, uint8 length, uint32 low, uint32 high) {
	CAN_FIFOMailBox_TypeDef &mailbox = simCan1.sFIFOMailBox[0];
	mailbox.RIR = (stdId & 0x7FFU) << CAN_RI0R_STID_Pos;
	mailbox.RDTR = length & CAN_RDT0R_DLC;
	mailbox.RDLR = low;
	mailbox.RDHR = high;
	simCan1.RF0R.value = (simCan1.RF0R.value & ~CAN_RF0R_FMP0) | 1U;
}
