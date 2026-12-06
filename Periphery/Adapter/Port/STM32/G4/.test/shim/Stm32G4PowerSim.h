#pragma once
// Register model of the G4 power block for the host tests: the PWR registers, the RCC reset flags, the Cortex low-power bit and the
// EXTI line 16 of the PVD, with the names that PowerAdapterG4.h reaches. Every name is the vendor's, and the bit values are the vendor's
// bit positions (stm32g431xx.h, stm32g4xx_ll_pwr.h). A test sets the flags and the PWR clock by hand. The wait-for-interrupt and the
// barrier are no-ops, so an entry into a low-power mode returns at once.
#include <System/System.h>
#include <SimTick.h>


// PWR_CR1 fields and PWR_CR2, CR3, CR4 bits.
#define PWR_CR1_LPMS_Msk            (0x7U << 0)
#define PWR_CR1_VOS_Msk             (0x3U << 9)
#define PWR_CR1_DBP_Msk             (0x1U << 8)
#define PWR_CR2_PVDE_Msk            (0x1U << 0)
#define PWR_CR2_PLS_Msk             (0x7U << 1)
#define PWR_CR2_PVDE                PWR_CR2_PVDE_Msk
#define PWR_CR3_EWUP1               (0x1U << 0)
#define PWR_CR3_EWUP2               (0x1U << 1)
#define PWR_CR3_EWUP3               (0x1U << 2)
#define PWR_CR3_EWUP4               (0x1U << 3)
#define PWR_CR3_EWUP5               (0x1U << 4)

// The low-power mode values of PWR_CR1.LPMS, the PVD levels of PWR_CR2.PLS and the wakeup pins of PWR_CR3.
#define PWR_CR1_LPMS_STOP0          (0x00000000U)
#define PWR_CR1_LPMS_STOP1          (0x00000001U)
#define PWR_CR1_LPMS_STANDBY        (0x00000003U)
#define PWR_CR1_LPMS_SHUTDOWN       (0x00000004U)
#define LL_PWR_MODE_STOP0           (PWR_CR1_LPMS_STOP0)
#define LL_PWR_MODE_STOP1           (PWR_CR1_LPMS_STOP1)
#define LL_PWR_MODE_STANDBY         (PWR_CR1_LPMS_STANDBY)
#define LL_PWR_MODE_SHUTDOWN        (PWR_CR1_LPMS_SHUTDOWN)
#define LL_PWR_PVDLEVEL_0           (0x0U << 1)
#define LL_PWR_PVDLEVEL_1           (0x1U << 1)
#define LL_PWR_PVDLEVEL_2           (0x2U << 1)
#define LL_PWR_PVDLEVEL_3           (0x3U << 1)
#define LL_PWR_PVDLEVEL_4           (0x4U << 1)
#define LL_PWR_PVDLEVEL_5           (0x5U << 1)
#define LL_PWR_PVDLEVEL_6           (0x6U << 1)
#define LL_PWR_PVDLEVEL_7           (0x7U << 1)
#define LL_PWR_WAKEUP_PIN1          (PWR_CR3_EWUP1)
#define LL_PWR_WAKEUP_PIN2          (PWR_CR3_EWUP2)
#define LL_PWR_WAKEUP_PIN3          (PWR_CR3_EWUP3)
#define LL_PWR_WAKEUP_PIN4          (PWR_CR3_EWUP4)
#define LL_PWR_WAKEUP_PIN5          (PWR_CR3_EWUP5)

// PWR_SR1 and PWR_SR2 flags, and the clear bit of PWR_SCR.
#define PWR_SR1_WUF1                (0x1U << 0)
#define PWR_SR1_WUF2                (0x1U << 1)
#define PWR_SR1_WUF3                (0x1U << 2)
#define PWR_SR1_WUF4                (0x1U << 3)
#define PWR_SR1_WUF5                (0x1U << 4)
#define PWR_SR1_SBF                 (0x1U << 8)
#define PWR_SR2_PVDO                (0x1U << 11)
#define PWR_SCR_CSBF                (0x1U << 3)
#define PWR_SCR_CWUF                (0x1U << 4)

// The PWR block. The field names are the vendor's.
struct PWR_TypeDef {
	uint32 CR1 = 0;
	uint32 CR2 = 0;
	uint32 CR3 = 0;
	uint32 CR4 = 0;
	uint32 SR1 = 0;
	uint32 SR2 = 0;
	uint32 SCR = 0;
};


inline PWR_TypeDef simPwr;
#define PWR (&simPwr)


// The RCC reset flags that the adapter reads (RCC_CSR), and the Cortex sleep-deep bit (SCB_SCR.SLEEPDEEP).
inline uint32 simRccCsr = 0;
inline bool simSleepDeep = false;
inline constexpr uint32 SimRccCsrLpwrrst = 1U << 31;
inline constexpr uint32 SimRccCsrWwdgrst = 1U << 30;
inline constexpr uint32 SimRccCsrIwdgrst = 1U << 29;
inline constexpr uint32 SimRccCsrSftrst = 1U << 28;
inline constexpr uint32 SimRccCsrPinrst = 1U << 26;
inline constexpr uint32 SimRccCsrBorrst = 1U << 25;
inline constexpr uint32 SimRccCsrObl = 1U << 27;
inline constexpr uint32 SimRccCsrRmvf = 1U << 24;

inline uint32 LL_RCC_IsActiveFlag_LPWRRST(void) { return (simRccCsr & SimRccCsrLpwrrst) != 0 ? 1U : 0U; }
inline uint32 LL_RCC_IsActiveFlag_WWDGRST(void) { return (simRccCsr & SimRccCsrWwdgrst) != 0 ? 1U : 0U; }
inline uint32 LL_RCC_IsActiveFlag_IWDGRST(void) { return (simRccCsr & SimRccCsrIwdgrst) != 0 ? 1U : 0U; }
inline uint32 LL_RCC_IsActiveFlag_SFTRST(void) { return (simRccCsr & SimRccCsrSftrst) != 0 ? 1U : 0U; }
inline uint32 LL_RCC_IsActiveFlag_PINRST(void) { return (simRccCsr & SimRccCsrPinrst) != 0 ? 1U : 0U; }
inline uint32 LL_RCC_IsActiveFlag_BORRST(void) { return (simRccCsr & SimRccCsrBorrst) != 0 ? 1U : 0U; }
inline uint32 LL_RCC_IsActiveFlag_OBLRST(void) { return (simRccCsr & SimRccCsrObl) != 0 ? 1U : 0U; }
inline void LL_RCC_ClearResetFlags(void) { simRccCsr &= ~SimRccCsrRmvf; }

inline void LL_LPM_EnableSleep(void) { simSleepDeep = false; }
inline void LL_LPM_EnableDeepSleep(void) { simSleepDeep = true; }


// The PWR clock: a test turns it on or off. With it off the PWR writes are lost, as on the chip.
inline bool simPwrClockEnabled = true;

#define LL_APB1_GRP1_PERIPH_PWR     (0x1U << 28)
inline uint32 LL_APB1_GRP1_IsEnabledClock(uint32 periphs) {
	return (simPwrClockEnabled && periphs == LL_APB1_GRP1_PERIPH_PWR) ? 1U : 0U;
}


// The PWR functions the adapter calls. A write that the clock gates is dropped, as on the chip.
inline void LL_PWR_SetPowerMode(uint32 lowPowerMode) {
	if (simPwrClockEnabled) {
		simPwr.CR1 = (simPwr.CR1 & ~PWR_CR1_LPMS_Msk) | lowPowerMode;
	}
}

inline void LL_PWR_ClearFlag_SB(void) {
	if (simPwrClockEnabled) {
		simPwr.SR1 &= ~PWR_SR1_SBF;
	}
}

inline void LL_PWR_ClearFlag_WU(void) {
	if (simPwrClockEnabled) {
		simPwr.SR1 &= ~(PWR_SR1_WUF1 | PWR_SR1_WUF2 | PWR_SR1_WUF3 | PWR_SR1_WUF4 | PWR_SR1_WUF5);
	}
}

inline uint32 LL_PWR_IsActiveFlag_SB(void) { return (simPwr.SR1 & PWR_SR1_SBF) != 0 ? 1U : 0U; }
inline uint32 LL_PWR_IsActiveFlag_WU1(void) { return (simPwr.SR1 & PWR_SR1_WUF1) != 0 ? 1U : 0U; }
inline uint32 LL_PWR_IsActiveFlag_WU2(void) { return (simPwr.SR1 & PWR_SR1_WUF2) != 0 ? 1U : 0U; }
inline uint32 LL_PWR_IsActiveFlag_WU3(void) { return (simPwr.SR1 & PWR_SR1_WUF3) != 0 ? 1U : 0U; }
inline uint32 LL_PWR_IsActiveFlag_WU4(void) { return (simPwr.SR1 & PWR_SR1_WUF4) != 0 ? 1U : 0U; }
inline uint32 LL_PWR_IsActiveFlag_WU5(void) { return (simPwr.SR1 & PWR_SR1_WUF5) != 0 ? 1U : 0U; }

inline void LL_PWR_EnablePVD(void) {
	if (simPwrClockEnabled) {
		simPwr.CR2 |= PWR_CR2_PVDE;
	}
}

inline void LL_PWR_DisablePVD(void) {
	if (simPwrClockEnabled) {
		simPwr.CR2 &= ~PWR_CR2_PVDE;
	}
}

inline uint32 LL_PWR_IsEnabledPVD(void) { return (simPwr.CR2 & PWR_CR2_PVDE) != 0 ? 1U : 0U; }

inline void LL_PWR_SetPVDLevel(uint32 pvdLevel) {
	if (simPwrClockEnabled) {
		simPwr.CR2 = (simPwr.CR2 & ~PWR_CR2_PLS_Msk) | pvdLevel;
	}
}

inline uint32 LL_PWR_IsActiveFlag_PVDO(void) { return (simPwr.SR2 & PWR_SR2_PVDO) != 0 ? 1U : 0U; }

// The polarity bit of a pin is cleared for a high level and set for a low level, in PWR_CR4.
inline void LL_PWR_SetWakeUpPinPolarityHigh(uint32 wakeUpPin) {
	if (simPwrClockEnabled) {
		simPwr.CR4 &= ~wakeUpPin;
	}
}

inline void LL_PWR_SetWakeUpPinPolarityLow(uint32 wakeUpPin) {
	if (simPwrClockEnabled) {
		simPwr.CR4 |= wakeUpPin;
	}
}

inline void LL_PWR_EnableWakeUpPin(uint32 wakeUpPin) {
	if (simPwrClockEnabled) {
		simPwr.CR3 |= wakeUpPin;
	}
}

inline void LL_PWR_DisableWakeUpPin(uint32 wakeUpPin) {
	if (simPwrClockEnabled) {
		simPwr.CR3 &= ~wakeUpPin;
	}
}


// The core instructions of the mode entry. Neither waits on the host.
inline void __DSB(void) { }
inline void __WFI(void) { }


// The EXTI model of the PVD line: the interrupt mask, the rising and falling trigger masks and the pending bits.
#define LL_EXTI_LINE_16             (0x1U << 16)
inline uint32 simExtiImr = 0;
inline uint32 simExtiRtsr = 0;
inline uint32 simExtiFtsr = 0;
inline uint32 simExtiPr = 0;

inline void LL_EXTI_EnableIT_0_31(uint32 line) { simExtiImr |= line; }
inline void LL_EXTI_DisableIT_0_31(uint32 line) { simExtiImr &= ~line; }
inline void LL_EXTI_EnableRisingTrig_0_31(uint32 line) { simExtiRtsr |= line; }
inline void LL_EXTI_DisableRisingTrig_0_31(uint32 line) { simExtiRtsr &= ~line; }
inline void LL_EXTI_EnableFallingTrig_0_31(uint32 line) { simExtiFtsr |= line; }
inline void LL_EXTI_DisableFallingTrig_0_31(uint32 line) { simExtiFtsr &= ~line; }
inline void LL_EXTI_ClearFlag_0_31(uint32 line) { simExtiPr &= ~line; }
inline uint32 LL_EXTI_IsActiveFlag_0_31(uint32 line) { return (simExtiPr & line) != 0 ? 1U : 0U; }
