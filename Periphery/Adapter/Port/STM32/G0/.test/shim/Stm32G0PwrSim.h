#pragma once
// Register model of the STM32G0 power block for the host tests: PWR, the reset flags of RCC, the EXTI lines the PVD uses, and
// the Cortex-M sleep and barrier calls that PowerAdapterG0.h makes. The names, signatures and bit values are those of the G0
// headers (stm32g071xx.h, stm32g0xx_ll_pwr.h, stm32g0xx_ll_rcc.h, stm32g0xx_ll_exti.h, stm32g0xx_ll_bus.h,
// stm32g0xx_ll_cortex.h). The chip is the G071 configuration: wakeup pins 1, 2, 4, 5 and 6 (no WKUP3), the PVD and the
// Shutdown mode. The bodies are the register effects only; the model runs no hardware, and a test sets the raw state.
#include <cstdint>


typedef struct {
	volatile uint32_t CR1;
	volatile uint32_t CR2;
	volatile uint32_t CR3;
	volatile uint32_t CR4;
	volatile uint32_t SR1;
	volatile uint32_t SR2;
	volatile uint32_t SCR;
} PWR_TypeDef;


typedef struct {
	volatile uint32_t CSR;
	volatile uint32_t APBENR1;
} RCC_TypeDef;


typedef struct {
	volatile uint32_t IMR1;
	volatile uint32_t RTSR1;
	volatile uint32_t FTSR1;
	volatile uint32_t RPR1;
	volatile uint32_t FPR1;
} EXTI_TypeDef;


inline PWR_TypeDef FakePwrRegisters{};
inline RCC_TypeDef FakeRccRegisters{};
inline EXTI_TypeDef FakeExtiRegisters{};
// SCB->SCR SLEEPDEEP, the one Cortex bit the power port writes.
inline uint32_t FakeSleepDeepBit = 0;


#define PWR (&FakePwrRegisters)
#define RCC (&FakeRccRegisters)
#define EXTI (&FakeExtiRegisters)


#define PWR_CR1_LPMS_Pos (0U)
#define PWR_CR1_LPMS_Msk (0x7U << PWR_CR1_LPMS_Pos)
#define PWR_CR1_LPMS PWR_CR1_LPMS_Msk
#define PWR_CR1_LPMS_0 (0x1U << PWR_CR1_LPMS_Pos)
#define PWR_CR1_LPMS_1 (0x2U << PWR_CR1_LPMS_Pos)
#define PWR_CR1_LPMS_2 (0x4U << PWR_CR1_LPMS_Pos)
#define PWR_CR1_VOS_Pos (9U)
#define PWR_CR1_VOS_Msk (0x3U << PWR_CR1_VOS_Pos)
#define PWR_CR1_VOS PWR_CR1_VOS_Msk
#define PWR_CR1_VOS_0 (0x1U << PWR_CR1_VOS_Pos)
#define PWR_CR1_VOS_1 (0x2U << PWR_CR1_VOS_Pos)

#define PWR_CR2_PVDE_Pos (0U)
#define PWR_CR2_PVDE_Msk (0x1U << PWR_CR2_PVDE_Pos)
#define PWR_CR2_PVDE PWR_CR2_PVDE_Msk
#define PWR_CR2_PVDFT_Pos (1U)
#define PWR_CR2_PVDFT_Msk (0x7U << PWR_CR2_PVDFT_Pos)
#define PWR_CR2_PVDFT PWR_CR2_PVDFT_Msk
#define PWR_CR2_PVDFT_0 (0x1U << PWR_CR2_PVDFT_Pos)
#define PWR_CR2_PVDFT_1 (0x2U << PWR_CR2_PVDFT_Pos)
#define PWR_CR2_PVDFT_2 (0x4U << PWR_CR2_PVDFT_Pos)
#define PWR_CR2_PVDRT_Pos (4U)
#define PWR_CR2_PVDRT_Msk (0x7U << PWR_CR2_PVDRT_Pos)
#define PWR_CR2_PVDRT PWR_CR2_PVDRT_Msk
#define PWR_CR2_PVDRT_0 (0x1U << PWR_CR2_PVDRT_Pos)
#define PWR_CR2_PVDRT_1 (0x2U << PWR_CR2_PVDRT_Pos)
#define PWR_CR2_PVDRT_2 (0x4U << PWR_CR2_PVDRT_Pos)

#define PWR_CR3_EWUP1_Pos (0U)
#define PWR_CR3_EWUP1_Msk (0x1U << PWR_CR3_EWUP1_Pos)
#define PWR_CR3_EWUP1 PWR_CR3_EWUP1_Msk
#define PWR_CR3_EWUP2_Pos (1U)
#define PWR_CR3_EWUP2_Msk (0x1U << PWR_CR3_EWUP2_Pos)
#define PWR_CR3_EWUP2 PWR_CR3_EWUP2_Msk
#define PWR_CR3_EWUP4_Pos (3U)
#define PWR_CR3_EWUP4_Msk (0x1U << PWR_CR3_EWUP4_Pos)
#define PWR_CR3_EWUP4 PWR_CR3_EWUP4_Msk
#define PWR_CR3_EWUP5_Pos (4U)
#define PWR_CR3_EWUP5_Msk (0x1U << PWR_CR3_EWUP5_Pos)
#define PWR_CR3_EWUP5 PWR_CR3_EWUP5_Msk
#define PWR_CR3_EWUP6_Pos (5U)
#define PWR_CR3_EWUP6_Msk (0x1U << PWR_CR3_EWUP6_Pos)
#define PWR_CR3_EWUP6 PWR_CR3_EWUP6_Msk

#define PWR_CR4_WP1 (0x1U << 0)
#define PWR_CR4_WP2 (0x1U << 1)
#define PWR_CR4_WP4 (0x1U << 3)
#define PWR_CR4_WP5 (0x1U << 4)
#define PWR_CR4_WP6 (0x1U << 5)

#define PWR_SR1_WUF1 (0x1U << 0)
#define PWR_SR1_WUF2 (0x1U << 1)
#define PWR_SR1_WUF4 (0x1U << 3)
#define PWR_SR1_WUF5 (0x1U << 4)
#define PWR_SR1_WUF6 (0x1U << 5)
#define PWR_SR1_SBF (0x1U << 8)
#define PWR_SR2_PVDO (0x1U << 11)
#define PWR_SCR_CSBF (0x1U << 8)
#define PWR_SCR_CWUF (0x3BU << 0)

#define RCC_APBENR1_PWREN (0x1U << 28)
#define RCC_CSR_RMVF (0x1U << 23)
#define RCC_CSR_OBLRSTF (0x1U << 25)
#define RCC_CSR_PINRSTF (0x1U << 26)
#define RCC_CSR_PWRRSTF (0x1U << 27)
#define RCC_CSR_SFTRSTF (0x1U << 28)
#define RCC_CSR_IWDGRSTF (0x1U << 29)
#define RCC_CSR_WWDGRSTF (0x1U << 30)
#define RCC_CSR_LPWRRSTF (0x1U << 31)

#define LL_EXTI_LINE_16 (0x1U << 16)

#define LL_PWR_MODE_STOP0 (0x0U)
#define LL_PWR_MODE_STOP1 (PWR_CR1_LPMS_0)
#define LL_PWR_MODE_STANDBY (PWR_CR1_LPMS_1 | PWR_CR1_LPMS_0)
#define LL_PWR_MODE_SHUTDOWN (PWR_CR1_LPMS_2)

#define LL_PWR_PVDLLEVEL_0 (0x0U)
#define LL_PWR_PVDLLEVEL_1 (PWR_CR2_PVDFT_0)
#define LL_PWR_PVDLLEVEL_2 (PWR_CR2_PVDFT_1)
#define LL_PWR_PVDLLEVEL_3 (PWR_CR2_PVDFT_1 | PWR_CR2_PVDFT_0)
#define LL_PWR_PVDLLEVEL_4 (PWR_CR2_PVDFT_2)
#define LL_PWR_PVDLLEVEL_5 (PWR_CR2_PVDFT_2 | PWR_CR2_PVDFT_0)
#define LL_PWR_PVDLLEVEL_6 (PWR_CR2_PVDFT_2 | PWR_CR2_PVDFT_1)

#define LL_PWR_PVDHLEVEL_0 (0x0U)
#define LL_PWR_PVDHLEVEL_1 (PWR_CR2_PVDRT_0)
#define LL_PWR_PVDHLEVEL_2 (PWR_CR2_PVDRT_1)
#define LL_PWR_PVDHLEVEL_3 (PWR_CR2_PVDRT_1 | PWR_CR2_PVDRT_0)
#define LL_PWR_PVDHLEVEL_4 (PWR_CR2_PVDRT_2)
#define LL_PWR_PVDHLEVEL_5 (PWR_CR2_PVDRT_2 | PWR_CR2_PVDRT_0)
#define LL_PWR_PVDHLEVEL_6 (PWR_CR2_PVDRT_2 | PWR_CR2_PVDRT_1)

#define LL_PWR_WAKEUP_PIN1 (PWR_CR3_EWUP1)
#define LL_PWR_WAKEUP_PIN2 (PWR_CR3_EWUP2)
#define LL_PWR_WAKEUP_PIN4 (PWR_CR3_EWUP4)
#define LL_PWR_WAKEUP_PIN5 (PWR_CR3_EWUP5)
#define LL_PWR_WAKEUP_PIN6 (PWR_CR3_EWUP6)

#define LL_APB1_GRP1_PERIPH_PWR (RCC_APBENR1_PWREN)


inline void __DSB(void) {
}


inline void __WFI(void) {
}


inline void LL_LPM_EnableSleep(void) {
	FakeSleepDeepBit = 0;
}


inline void LL_LPM_EnableDeepSleep(void) {
	FakeSleepDeepBit = 1;
}


inline void LL_PWR_SetPowerMode(uint32_t LowPowerMode) {
	FakePwrRegisters.CR1 = (FakePwrRegisters.CR1 & ~PWR_CR1_LPMS_Msk) | LowPowerMode;
}


inline void LL_PWR_EnablePVD(void) {
	FakePwrRegisters.CR2 |= PWR_CR2_PVDE;
}


inline void LL_PWR_DisablePVD(void) {
	FakePwrRegisters.CR2 &= ~PWR_CR2_PVDE;
}


inline uint32_t LL_PWR_IsEnabledPVD(void) {
	return ((FakePwrRegisters.CR2 & PWR_CR2_PVDE) == PWR_CR2_PVDE) ? 1U : 0U;
}


inline void LL_PWR_SetPVDLowLevel(uint32_t PVDLowLevel) {
	FakePwrRegisters.CR2 = (FakePwrRegisters.CR2 & ~PWR_CR2_PVDFT_Msk) | PVDLowLevel;
}


inline void LL_PWR_SetPVDHighLevel(uint32_t PVDHighLevel) {
	FakePwrRegisters.CR2 = (FakePwrRegisters.CR2 & ~PWR_CR2_PVDRT_Msk) | PVDHighLevel;
}


inline uint32_t LL_PWR_IsActiveFlag_PVDO(void) {
	return ((FakePwrRegisters.SR2 & PWR_SR2_PVDO) == PWR_SR2_PVDO) ? 1U : 0U;
}


inline void LL_PWR_EnableWakeUpPin(uint32_t WakeUpPin) {
	FakePwrRegisters.CR3 |= WakeUpPin;
}


inline void LL_PWR_DisableWakeUpPin(uint32_t WakeUpPin) {
	FakePwrRegisters.CR3 &= ~WakeUpPin;
}


inline void LL_PWR_SetWakeUpPinPolarityHigh(uint32_t WakeUpPin) {
	FakePwrRegisters.CR4 &= ~WakeUpPin;
}


inline void LL_PWR_SetWakeUpPinPolarityLow(uint32_t WakeUpPin) {
	FakePwrRegisters.CR4 |= WakeUpPin;
}


inline uint32_t LL_PWR_IsActiveFlag_SB(void) {
	return ((FakePwrRegisters.SR1 & PWR_SR1_SBF) == PWR_SR1_SBF) ? 1U : 0U;
}


inline void LL_PWR_ClearFlag_SB(void) {
	FakePwrRegisters.SCR = PWR_SCR_CSBF;
	FakePwrRegisters.SR1 &= ~PWR_SR1_SBF;
}


inline void LL_PWR_ClearFlag_WU(void) {
	FakePwrRegisters.SCR = PWR_SCR_CWUF;
	FakePwrRegisters.SR1 &= ~(PWR_SR1_WUF1 | PWR_SR1_WUF2 | PWR_SR1_WUF4 | PWR_SR1_WUF5 | PWR_SR1_WUF6);
}


inline uint32_t LL_PWR_IsActiveFlag_WU1(void) {
	return ((FakePwrRegisters.SR1 & PWR_SR1_WUF1) == PWR_SR1_WUF1) ? 1U : 0U;
}


inline uint32_t LL_PWR_IsActiveFlag_WU2(void) {
	return ((FakePwrRegisters.SR1 & PWR_SR1_WUF2) == PWR_SR1_WUF2) ? 1U : 0U;
}


inline uint32_t LL_PWR_IsActiveFlag_WU4(void) {
	return ((FakePwrRegisters.SR1 & PWR_SR1_WUF4) == PWR_SR1_WUF4) ? 1U : 0U;
}


inline uint32_t LL_PWR_IsActiveFlag_WU5(void) {
	return ((FakePwrRegisters.SR1 & PWR_SR1_WUF5) == PWR_SR1_WUF5) ? 1U : 0U;
}


inline uint32_t LL_PWR_IsActiveFlag_WU6(void) {
	return ((FakePwrRegisters.SR1 & PWR_SR1_WUF6) == PWR_SR1_WUF6) ? 1U : 0U;
}


inline void LL_EXTI_EnableIT_0_31(uint32_t ExtiLine) {
	FakeExtiRegisters.IMR1 |= ExtiLine;
}


inline void LL_EXTI_DisableIT_0_31(uint32_t ExtiLine) {
	FakeExtiRegisters.IMR1 &= ~ExtiLine;
}


inline void LL_EXTI_EnableRisingTrig_0_31(uint32_t ExtiLine) {
	FakeExtiRegisters.RTSR1 |= ExtiLine;
}


inline void LL_EXTI_DisableRisingTrig_0_31(uint32_t ExtiLine) {
	FakeExtiRegisters.RTSR1 &= ~ExtiLine;
}


inline void LL_EXTI_EnableFallingTrig_0_31(uint32_t ExtiLine) {
	FakeExtiRegisters.FTSR1 |= ExtiLine;
}


inline void LL_EXTI_DisableFallingTrig_0_31(uint32_t ExtiLine) {
	FakeExtiRegisters.FTSR1 &= ~ExtiLine;
}


inline void LL_EXTI_ClearRisingFlag_0_31(uint32_t ExtiLine) {
	FakeExtiRegisters.RPR1 = ExtiLine;
}


inline void LL_EXTI_ClearFallingFlag_0_31(uint32_t ExtiLine) {
	FakeExtiRegisters.FPR1 = ExtiLine;
}


inline uint32_t LL_EXTI_IsActiveRisingFlag_0_31(uint32_t ExtiLine) {
	return FakeExtiRegisters.RPR1 & ExtiLine;
}


inline uint32_t LL_EXTI_IsActiveFallingFlag_0_31(uint32_t ExtiLine) {
	return FakeExtiRegisters.FPR1 & ExtiLine;
}


inline uint32_t LL_APB1_GRP1_IsEnabledClock(uint32_t Periphs) {
	return ((FakeRccRegisters.APBENR1 & Periphs) == Periphs) ? 1U : 0U;
}


inline uint32_t LL_RCC_IsActiveFlag_LPWRRST(void) {
	return ((FakeRccRegisters.CSR & RCC_CSR_LPWRRSTF) == RCC_CSR_LPWRRSTF) ? 1U : 0U;
}


inline uint32_t LL_RCC_IsActiveFlag_WWDGRST(void) {
	return ((FakeRccRegisters.CSR & RCC_CSR_WWDGRSTF) == RCC_CSR_WWDGRSTF) ? 1U : 0U;
}


inline uint32_t LL_RCC_IsActiveFlag_IWDGRST(void) {
	return ((FakeRccRegisters.CSR & RCC_CSR_IWDGRSTF) == RCC_CSR_IWDGRSTF) ? 1U : 0U;
}


inline uint32_t LL_RCC_IsActiveFlag_SFTRST(void) {
	return ((FakeRccRegisters.CSR & RCC_CSR_SFTRSTF) == RCC_CSR_SFTRSTF) ? 1U : 0U;
}


inline uint32_t LL_RCC_IsActiveFlag_OBLRST(void) {
	return ((FakeRccRegisters.CSR & RCC_CSR_OBLRSTF) == RCC_CSR_OBLRSTF) ? 1U : 0U;
}


inline uint32_t LL_RCC_IsActiveFlag_PINRST(void) {
	return ((FakeRccRegisters.CSR & RCC_CSR_PINRSTF) == RCC_CSR_PINRSTF) ? 1U : 0U;
}


inline uint32_t LL_RCC_IsActiveFlag_PWRRST(void) {
	return ((FakeRccRegisters.CSR & RCC_CSR_PWRRSTF) == RCC_CSR_PWRRSTF) ? 1U : 0U;
}


inline void LL_RCC_ClearResetFlags(void) {
	FakeRccRegisters.CSR |= RCC_CSR_RMVF;
}
