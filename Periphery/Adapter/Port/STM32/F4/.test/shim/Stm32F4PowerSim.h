#pragma once
// Register model of the F4 power block for the host tests. It has the PWR, RCC reset-flag, SCB and RTC flag names that
// PowerAdapterF4.h reaches, the EXTI line 16 bits of the PVD, and the vendor bit values of those names. The clock of PWR is a
// flag the test sets. The wait-for-interrupt and the barrier are no-ops, so a Stop or Standby entry returns at once.
#include <System/System.h>
#include <SimTick.h>


// PWR_CR bits.
#define PWR_CR_LPDS          (0x1U << 0)
#define PWR_CR_PDDS          (0x1U << 1)
#define PWR_CR_CWUF          (0x1U << 2)
#define PWR_CR_CSBF          (0x1U << 3)
#define PWR_CR_PVDE          (0x1U << 4)
#define PWR_CR_PLS           (0x7U << 5)
#define PWR_CR_DBP           (0x1U << 8)
#define PWR_CR_VOS           (0x3U << 14)

// PWR_CSR bits.
#define PWR_CSR_WUF         (0x1U << 0)
#define PWR_CSR_SBF         (0x1U << 1)
#define PWR_CSR_PVDO        (0x1U << 2)
#define PWR_CSR_EWUP        (0x1U << 8)

// RCC_CSR reset flags.
#define RCC_CSR_RMVF        (0x1U << 24)
#define RCC_CSR_PINRSTF     (0x1U << 26)
#define RCC_CSR_PORRSTF     (0x1U << 27)
#define RCC_CSR_SFTRSTF     (0x1U << 28)
#define RCC_CSR_IWDGRSTF    (0x1U << 29)
#define RCC_CSR_WWDGRSTF    (0x1U << 30)
#define RCC_CSR_LPWRRSTF    (0x1U << 31)
#define RCC_CSR_BORRSTF     (0x1U << 25)

// RTC_ISR flags of the wakeup sources. The F4 has no tamper flag in this set.
#define RTC_ISR_ALRAF       (0x1U << 8)
#define RTC_ISR_ALRBF       (0x1U << 9)
#define RTC_ISR_WUTF        (0x1U << 10)
#define RTC_ISR_TSF         (0x1U << 11)

// SCB and the low-power mode bits.
#define SCB_SCR_SLEEPDEEP_Msk (0x1U << 2)

// The wakeup pin and the PVD level and mode values of the vendor header.
#define LL_PWR_WAKEUP_PIN1          PWR_CSR_EWUP
#define LL_PWR_PVDLEVEL_0           0x00000000U
#define LL_PWR_PVDLEVEL_1           (0x1U << 5)
#define LL_PWR_PVDLEVEL_2           (0x2U << 5)
#define LL_PWR_PVDLEVEL_3           (0x3U << 5)
#define LL_PWR_PVDLEVEL_4           (0x4U << 5)
#define LL_PWR_PVDLEVEL_5           (0x5U << 5)
#define LL_PWR_PVDLEVEL_6           (0x6U << 5)
#define LL_PWR_PVDLEVEL_7           (0x7U << 5)
#define LL_PWR_MODE_STOP_MAINREGU   0x00000000U
#define LL_PWR_MODE_STOP_LPREGU     0x00000001U
#define LL_PWR_MODE_STANDBY         0x00000003U

// EXTI line 16 (the PVD) and its register model.
#define LL_EXTI_LINE_16             (0x1U << 16)
#define LL_APB1_GRP1_PERIPH_PWR     (0x1U << 28)


struct PWR_TypeDef {
	uint32 CR = 0;
	uint32 CSR = 0;
};


struct RCC_TypeDef {
	uint32 CSR = 0;
};


struct SCB_Type {
	uint32 SCR = 0;
};


struct RTC_TypeDef {
	uint32 ISR = 0;
};


// The register models the adapter reaches through the names RCC, SCB and RTC. A test sets them directly.
inline RCC_TypeDef simRcc;
inline SCB_Type simScb;
inline RTC_TypeDef simRtc;
#define RCC (&simRcc)
#define SCB (&simScb)
#define RTC (&simRtc)


// The EXTI model of the PVD line: the interrupt mask, the rising and falling trigger masks and the pending bits.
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


// The PWR clock: a test turns it on or off.
inline bool simPwrClockEnabled = true;

inline uint32 LL_APB1_GRP1_IsEnabledClock(uint32) { return simPwrClockEnabled ? 1U : 0U; }


// The bit helpers of CMSIS, on the plain registers of the model.
#define READ_BIT(REG, BIT)          ((REG) & (BIT))
#define SET_BIT(REG, BIT)           ((REG) |= (BIT))
#define CLEAR_BIT(REG, BIT)         ((REG) &= ~(BIT))
#define MODIFY_REG(REG, CLEARMASK, SETMASK) ((REG) = (((REG) & ~(CLEARMASK)) | (SETMASK)))


// The core instructions of the mode entry. Neither waits on the host.
inline void __DSB() { }
inline void __WFI() { }
