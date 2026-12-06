#pragma once
// Register model of the G4 OPAMP for the host tests. It has the LL functions and constants that OPAMPAdapterG4.h reaches, and
// nothing else. The control and status register keeps the enable bit, the lock bit, the forced-output bit and the PGA gain field
// with the RM0440 bit positions. LL_OPAMP_DeInit() refuses while the lock bit is set, as the vendor function does, and resets the
// control register and the timer-controlled mux register otherwise. The other option constants are the shim's own codes, because
// the tests check which instance and which bits are touched, not the option encodings. The clock comes from the shared F4 host
// shim, which the test build puts on its include path.
#include <System/System.h>
#include <SimTick.h>
#include <Stm32G4DmaSim.h>
#include <vector>


struct OPAMP_TypeDef {
	uint32 CSR = 0;
	uint32 RESERVED[5] = { 0, 0, 0, 0, 0 };
	uint32 TCMR = 0;
};


#define OPAMP_CSR_OPAMPxEN (0x1U << 0)
#define OPAMP_CSR_FORCEVP  (0x1U << 1)
#define OPAMP_CSR_PGGAIN_0 (0x1U << 14)
#define OPAMP_CSR_PGGAIN_1 (0x2U << 14)
#define OPAMP_CSR_PGGAIN_2 (0x4U << 14)
#define OPAMP_CSR_PGGAIN_3 (0x8U << 14)
#define OPAMP_CSR_PGGAIN_4 (0x10U << 14)
#define OPAMP_CSR_PGGAIN   (OPAMP_CSR_PGGAIN_0 | OPAMP_CSR_PGGAIN_1 | OPAMP_CSR_PGGAIN_2 | OPAMP_CSR_PGGAIN_3 | OPAMP_CSR_PGGAIN_4)
#define OPAMP_CSR_LOCK     (0x1U << 31)

// The instances the port compares with. The tests use the shim's own OPAMP_TypeDef objects; the pointers name them.
inline OPAMP_TypeDef simOpamp1;
inline OPAMP_TypeDef simOpamp2;
#define OPAMP1 (&simOpamp1)
#define OPAMP2 (&simOpamp2)

#define LL_APB2_GRP1_PERIPH_SYSCFG 0x00000001U

// A test turns this off to model the SYSCFG clock that the BSP has not enabled.
inline bool simSyscfgClockEnabled = true;

inline uint32 LL_APB2_GRP1_IsEnabledClock(uint32) {
	return simSyscfgClockEnabled ? 1U : 0U;
}


#define LL_OPAMP_DELAY_STARTUP_US 6U

#define LL_OPAMP_MODE_FUNCTIONAL 0x00000000U
#define LL_OPAMP_MODE_CALIBRATION (OPAMP_CSR_OPAMPxEN)
#define LL_OPAMP_MODE_FOLLOWER (OPAMP_CSR_PGGAIN_1)

#define LL_OPAMP_PGA_GAIN_2_OR_MINUS_1 (0x00000000U)
#define LL_OPAMP_PGA_GAIN_4_OR_MINUS_3 (OPAMP_CSR_PGGAIN_0)
#define LL_OPAMP_PGA_GAIN_8_OR_MINUS_7 (OPAMP_CSR_PGGAIN_1)
#define LL_OPAMP_PGA_GAIN_16_OR_MINUS_15 (OPAMP_CSR_PGGAIN_1 | OPAMP_CSR_PGGAIN_0)
#define LL_OPAMP_PGA_GAIN_32_OR_MINUS_31 (OPAMP_CSR_PGGAIN_2)
#define LL_OPAMP_PGA_GAIN_64_OR_MINUS_63 (OPAMP_CSR_PGGAIN_2 | OPAMP_CSR_PGGAIN_0)

#define LL_OPAMP_INPUT_NONINVERT_IO0 0x00000000U
#define LL_OPAMP_INPUT_NONINVERT_IO1 0x00000001U
#define LL_OPAMP_INPUT_NONINVERT_IO2 0x00000002U
#define LL_OPAMP_INPUT_NONINVERT_IO3 0x00000003U
#define LL_OPAMP_INPUT_NONINVERT_DAC 0x00000004U
#define LL_OPAMP_INPUT_INVERT_IO0 0x00000000U
#define LL_OPAMP_INPUT_INVERT_IO1 0x00000001U
#define LL_OPAMP_INPUT_INVERT_CONNECT_NO 0x00000002U

#define LL_OPAMP_INTERNAL_OUTPUT_DISABLED 0x00000000U
#define LL_OPAMP_INTERNAL_OUTPUT_ENABLED 0x00000001U

#define LL_OPAMP_POWERMODE_NORMALSPEED 0x00000000U
#define LL_OPAMP_POWERMODE_HIGHSPEED 0x00000001U

#define LL_OPAMP_TRIMMING_USER 0x00000000U
#define LL_OPAMP_TRIMMING_NMOS 0x00000001U
#define LL_OPAMP_TRIMMING_PMOS 0x00000002U


// LL_OPAMP_DeInit() refuses while the lock bit of the control register is set. Each call is recorded, so a test can see which
// instance was reset.
inline std::vector<const OPAMP_TypeDef *> simOpampDeInitCalls;

inline ErrorStatus LL_OPAMP_DeInit(OPAMP_TypeDef *OPAMPx) {
	simOpampDeInitCalls.push_back(OPAMPx);
	if ((OPAMPx->CSR & OPAMP_CSR_LOCK) != 0) {
		return ERROR;
	}

	OPAMPx->CSR = 0;
	OPAMPx->TCMR = 0;
	return SUCCESS;
}

inline uint32 LL_OPAMP_IsEnabled(OPAMP_TypeDef *OPAMPx) { return (OPAMPx->CSR & OPAMP_CSR_OPAMPxEN) != 0; }
inline uint32 LL_OPAMP_IsLocked(OPAMP_TypeDef *OPAMPx) { return (OPAMPx->CSR & OPAMP_CSR_LOCK) != 0; }

// A locked register ignores the writes of the enable bit, as the hardware does.
inline void LL_OPAMP_Enable(OPAMP_TypeDef *OPAMPx) {
	if (!LL_OPAMP_IsLocked(OPAMPx)) {
		OPAMPx->CSR |= OPAMP_CSR_OPAMPxEN;
	}
}

inline void LL_OPAMP_Disable(OPAMP_TypeDef *OPAMPx) {
	if (!LL_OPAMP_IsLocked(OPAMPx)) {
		OPAMPx->CSR &= ~OPAMP_CSR_OPAMPxEN;
	}
}

// The gain field is the only part of the control register the tests look at while the amplifier runs.
inline void LL_OPAMP_SetPGAGain(OPAMP_TypeDef *OPAMPx, uint32 PGAGain) {
	const uint32 gainField = OPAMP_CSR_PGGAIN_0 | OPAMP_CSR_PGGAIN_1 | OPAMP_CSR_PGGAIN_2;
	OPAMPx->CSR = (OPAMPx->CSR & ~gainField) | PGAGain;
}

inline void LL_OPAMP_SetMode(OPAMP_TypeDef *, uint32) { }
inline void LL_OPAMP_SetFunctionalMode(OPAMP_TypeDef *, uint32) { }
inline void LL_OPAMP_SetInputNonInverting(OPAMP_TypeDef *, uint32) { }
inline void LL_OPAMP_SetInternalOutput(OPAMP_TypeDef *, uint32) { }
inline uint32 LL_OPAMP_GetInternalOutput(OPAMP_TypeDef *) { return LL_OPAMP_INTERNAL_OUTPUT_DISABLED; }
inline void LL_OPAMP_SetPowerMode(OPAMP_TypeDef *, uint32) { }
inline void LL_OPAMP_SetTrimmingMode(OPAMP_TypeDef *, uint32) { }
inline void LL_OPAMP_SetCalibrationSelection(OPAMP_TypeDef *, uint32) { }
inline void LL_OPAMP_SetTrimmingValue(OPAMP_TypeDef *, uint32, uint32) { }
inline uint32 LL_OPAMP_IsCalibrationOutputSet(OPAMP_TypeDef *) { return 0; }
