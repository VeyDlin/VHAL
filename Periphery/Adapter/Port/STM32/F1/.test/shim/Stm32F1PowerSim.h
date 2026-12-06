#pragma once
// Register model of the STM32F1 power interface for the host tests: PWR (CR and CSR), the reset flags of RCC_CSR, the standby
// and deep-sleep bits of SCB_SCR, the PVD line of EXTI, the alarm flag of the RTC control register, the PWR clock, and WFI and DSB.
// The names and the bit values are those of the F1 CMSIS and LL headers, and nothing else is modelled. The registers keep what
// is written; a test sets the flags the hardware would set, and the model records the state seen at each WFI, because the
// adapter clears the deep-sleep bits after the core wakes.
#include <System/System.h>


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


struct EXTI_TypeDef {
	uint32 IMR = 0;
	uint32 EMR = 0;
	uint32 RTSR = 0;
	uint32 FTSR = 0;
	uint32 SWIER = 0;
	uint32 PR = 0;
};


struct RTC_TypeDef {
	uint32 CRL = 0;
};


inline PWR_TypeDef simPwr;
inline RCC_TypeDef simRcc;
inline SCB_Type simScb;
inline EXTI_TypeDef simExti;
inline RTC_TypeDef simRtc;
#define PWR (&simPwr)
#define RCC (&simRcc)
#define SCB (&simScb)
#define EXTI (&simExti)
#define RTC (&simRtc)


// The clock enables of APB1ENR that the port reads.
inline uint32 simApb1Enabled = 0;

// The state seen by the last WFI, and the number of WFI and DSB calls.
inline uint32 simWfiCount = 0;
inline uint32 simWfiCr = 0;
inline bool simWfiSleepDeep = false;
inline uint32 simDsbCount = 0;


// PWR_CR bits.
#define PWR_CR_LPDS          (1U << 0)
#define PWR_CR_PDDS          (1U << 1)
#define PWR_CR_CWUF          (1U << 2)
#define PWR_CR_CSBF          (1U << 3)
#define PWR_CR_PVDE          (1U << 4)
#define PWR_CR_PLS           (7U << 5)
#define PWR_CR_PLS_LEV0      (0U << 5)
#define PWR_CR_PLS_LEV1      (1U << 5)
#define PWR_CR_PLS_LEV2      (2U << 5)
#define PWR_CR_PLS_LEV3      (3U << 5)
#define PWR_CR_PLS_LEV4      (4U << 5)
#define PWR_CR_PLS_LEV5      (5U << 5)
#define PWR_CR_PLS_LEV6      (6U << 5)
#define PWR_CR_PLS_LEV7      (7U << 5)
#define PWR_CR_DBP           (1U << 8)

// PWR_CSR bits.
#define PWR_CSR_WUF          (1U << 0)
#define PWR_CSR_SBF          (1U << 1)
#define PWR_CSR_PVDO         (1U << 2)
#define PWR_CSR_EWUP         (1U << 8)

// RCC_CSR reset flags and RMVF.
#define RCC_CSR_RMVF        (1U << 24)
#define RCC_CSR_PINRSTF     (1U << 26)
#define RCC_CSR_PORRSTF     (1U << 27)
#define RCC_CSR_SFTRSTF     (1U << 28)
#define RCC_CSR_IWDGRSTF    (1U << 29)
#define RCC_CSR_WWDGRSTF    (1U << 30)
#define RCC_CSR_LPWRRSTF    (1U << 31)

// SCB_SCR and RTC_CRL bits.
#define SCB_SCR_SLEEPDEEP_Msk (1U << 2)
#define RTC_CRL_ALRF          (1U << 1)

// The PWR clock enable of APB1ENR.
#define LL_APB1_GRP1_PERIPH_PWR (1U << 28)

// The PVD levels, as the PLS field of PWR_CR.
#define LL_PWR_PVDLEVEL_0    PWR_CR_PLS_LEV0
#define LL_PWR_PVDLEVEL_1    PWR_CR_PLS_LEV1
#define LL_PWR_PVDLEVEL_2    PWR_CR_PLS_LEV2
#define LL_PWR_PVDLEVEL_3    PWR_CR_PLS_LEV3
#define LL_PWR_PVDLEVEL_4    PWR_CR_PLS_LEV4
#define LL_PWR_PVDLEVEL_5    PWR_CR_PLS_LEV5
#define LL_PWR_PVDLEVEL_6    PWR_CR_PLS_LEV6
#define LL_PWR_PVDLEVEL_7    PWR_CR_PLS_LEV7

// The low-power modes, as the PDDS and LPDS bits of PWR_CR.
#define LL_PWR_MODE_STOP_MAINREGU 0x00000000U
#define LL_PWR_MODE_STOP_LPREGU   (PWR_CR_LPDS)
#define LL_PWR_MODE_STANDBY       (PWR_CR_PDDS)

// EXTI line 16 is the PVD output.
#define LL_EXTI_LINE_16 (1U << 16)


inline uint32 LL_APB1_GRP1_IsEnabledClock(uint32 Periphs) {
	return (simApb1Enabled & Periphs) == Periphs ? 1U : 0U;
}


inline void __DSB(void) {
	simDsbCount++;
}


// Records the state the core is in when it waits: the PWR control register and SLEEPDEEP. The core does not wake in the model.
inline void __WFI(void) {
	simWfiCount++;
	simWfiCr = simPwr.CR;
	simWfiSleepDeep = (simScb.SCR & SCB_SCR_SLEEPDEEP_Msk) != 0;
}


inline void LL_EXTI_EnableIT_0_31(uint32 ExtiLine) {
	simExti.IMR |= ExtiLine;
}


inline void LL_EXTI_DisableIT_0_31(uint32 ExtiLine) {
	simExti.IMR &= ~ExtiLine;
}


inline void LL_EXTI_EnableRisingTrig_0_31(uint32 ExtiLine) {
	simExti.RTSR |= ExtiLine;
}


inline void LL_EXTI_DisableRisingTrig_0_31(uint32 ExtiLine) {
	simExti.RTSR &= ~ExtiLine;
}


inline void LL_EXTI_EnableFallingTrig_0_31(uint32 ExtiLine) {
	simExti.FTSR |= ExtiLine;
}


inline void LL_EXTI_DisableFallingTrig_0_31(uint32 ExtiLine) {
	simExti.FTSR &= ~ExtiLine;
}


inline uint32 LL_EXTI_IsActiveFlag_0_31(uint32 ExtiLine) {
	return (simExti.PR & ExtiLine) == ExtiLine ? 1U : 0U;
}


// The pending bits are cleared by writing a one to them.
inline void LL_EXTI_ClearFlag_0_31(uint32 ExtiLine) {
	simExti.PR &= ~ExtiLine;
}
