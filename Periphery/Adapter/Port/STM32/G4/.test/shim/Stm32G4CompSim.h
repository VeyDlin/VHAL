#pragma once
// Register model of the G4 comparator for the host tests. It has the LL functions and constants that COMPAdapterG4.h reaches, and
// nothing else. The comparator control register keeps the enable bit and the lock bit, and LL_COMP_DeInit() refuses while the
// lock bit is set, as the vendor function does. The EXTI lines are modelled as the interrupt, event, trigger and pending
// registers of the two banks. The option constants are the shim's own codes: the tests check which instance and which bits
// are touched, not the option encodings. The clock of the SYSCFG bus is a switch the tests turn off. The clock comes from the
// shared F4 host shim, which the test build puts on its include path.
#include <System/System.h>
#include <SimTick.h>
#include <Stm32G4DmaSim.h>
#include <vector>


// The chip the shim models. The adapter maps each comparator to its EXTI line by the chip macro, and G474 has all seven comparators,
// so every mapping is compiled.
#define STM32G474xx

struct COMP_TypeDef {
	uint32 CSR = 0;
};


#define COMP_CSR_EN   (0x1U << 0)
#define COMP_CSR_LOCK (0x1U << 31)

// The instances the port compares with. The tests use their own COMP_TypeDef objects; the pointers name them.
inline COMP_TypeDef simComp1;
inline COMP_TypeDef simComp2;
inline COMP_TypeDef simComp3;
inline COMP_TypeDef simComp4;
inline COMP_TypeDef simComp5;
inline COMP_TypeDef simComp6;
inline COMP_TypeDef simComp7;
#define COMP1 (&simComp1)
#define COMP2 (&simComp2)
#define COMP3 (&simComp3)
#define COMP4 (&simComp4)
#define COMP5 (&simComp5)
#define COMP6 (&simComp6)
#define COMP7 (&simComp7)

#define LL_APB2_GRP1_PERIPH_SYSCFG 0x00000001U

// A test turns this off to model the SYSCFG clock that the BSP has not enabled.
inline bool simSyscfgClockEnabled = true;

inline uint32 LL_APB2_GRP1_IsEnabledClock(uint32) {
	return simSyscfgClockEnabled ? 1U : 0U;
}


struct LL_COMP_InitTypeDef {
	uint32 InputPlus;
	uint32 InputMinus;
	uint32 InputHysteresis;
	uint32 OutputPolarity;
	uint32 OutputBlankingSource;
};


#define LL_COMP_DELAY_STARTUP_US 5U
#define LL_COMP_DELAY_VOLTAGE_SCALER_STAB_US 200U
#define LL_COMP_OUTPUT_LEVEL_HIGH 0x00000001U
#define LL_COMP_OUTPUTPOL_NONINVERTED 0x00000000U
#define LL_COMP_OUTPUTPOL_INVERTED 0x00000001U

#define LL_COMP_INPUT_PLUS_IO1 0x00000001U
#define LL_COMP_INPUT_PLUS_IO2 0x00000002U
#define LL_COMP_INPUT_MINUS_1_4VREFINT 0x00000011U
#define LL_COMP_INPUT_MINUS_1_2VREFINT 0x00000012U
#define LL_COMP_INPUT_MINUS_3_4VREFINT 0x00000013U
#define LL_COMP_INPUT_MINUS_VREFINT 0x00000014U
#define LL_COMP_INPUT_MINUS_DAC1_CH1 0x00000021U
#define LL_COMP_INPUT_MINUS_DAC1_CH2 0x00000022U
#define LL_COMP_INPUT_MINUS_DAC2_CH1 0x00000023U
#define LL_COMP_INPUT_MINUS_DAC3_CH1 0x00000024U
#define LL_COMP_INPUT_MINUS_DAC3_CH2 0x00000025U
#define LL_COMP_INPUT_MINUS_DAC4_CH1 0x00000026U
#define LL_COMP_INPUT_MINUS_DAC4_CH2 0x00000027U
#define LL_COMP_INPUT_MINUS_IO1 0x00000031U
#define LL_COMP_INPUT_MINUS_IO2 0x00000032U

#define LL_COMP_HYSTERESIS_NONE 0x00000000U
#define LL_COMP_HYSTERESIS_10MV 0x00000001U
#define LL_COMP_HYSTERESIS_20MV 0x00000002U
#define LL_COMP_HYSTERESIS_30MV 0x00000003U
#define LL_COMP_HYSTERESIS_40MV 0x00000004U
#define LL_COMP_HYSTERESIS_50MV 0x00000005U
#define LL_COMP_HYSTERESIS_60MV 0x00000006U
#define LL_COMP_HYSTERESIS_70MV 0x00000007U
#define LL_COMP_HYSTERESIS_LOW 0x00000008U
#define LL_COMP_HYSTERESIS_MEDIUM 0x00000009U
#define LL_COMP_HYSTERESIS_HIGH 0x0000000AU

#define LL_COMP_BLANKINGSRC_NONE 0x00000000U
#define LL_COMP_BLANKINGSRC_TIM1_OC5_COMP1 0x00000101U
#define LL_COMP_BLANKINGSRC_TIM1_OC5_COMP2 0x00000102U
#define LL_COMP_BLANKINGSRC_TIM1_OC5_COMP3 0x00000103U
#define LL_COMP_BLANKINGSRC_TIM1_OC5_COMP4 0x00000104U
#define LL_COMP_BLANKINGSRC_TIM1_OC5_COMP5 0x00000105U
#define LL_COMP_BLANKINGSRC_TIM1_OC5_COMP6 0x00000106U
#define LL_COMP_BLANKINGSRC_TIM1_OC5_COMP7 0x00000107U
#define LL_COMP_BLANKINGSRC_TIM2_OC3_COMP1 0x00000201U
#define LL_COMP_BLANKINGSRC_TIM2_OC3_COMP2 0x00000202U
#define LL_COMP_BLANKINGSRC_TIM2_OC3_COMP5 0x00000205U
#define LL_COMP_BLANKINGSRC_TIM2_OC4_COMP3 0x00000203U
#define LL_COMP_BLANKINGSRC_TIM2_OC4_COMP6 0x00000206U
#define LL_COMP_BLANKINGSRC_TIM3_OC3_COMP1 0x00000301U
#define LL_COMP_BLANKINGSRC_TIM3_OC3_COMP2 0x00000302U
#define LL_COMP_BLANKINGSRC_TIM3_OC3_COMP3 0x00000303U
#define LL_COMP_BLANKINGSRC_TIM3_OC3_COMP5 0x00000305U
#define LL_COMP_BLANKINGSRC_TIM3_OC3_COMP7 0x00000307U
#define LL_COMP_BLANKINGSRC_TIM3_OC4_COMP4 0x00000304U
#define LL_COMP_BLANKINGSRC_TIM4_OC3 0x00000401U
#define LL_COMP_BLANKINGSRC_TIM8_OC5_COMP1 0x00000801U
#define LL_COMP_BLANKINGSRC_TIM8_OC5_COMP2 0x00000802U
#define LL_COMP_BLANKINGSRC_TIM8_OC5_COMP3 0x00000803U
#define LL_COMP_BLANKINGSRC_TIM8_OC5_COMP4 0x00000804U
#define LL_COMP_BLANKINGSRC_TIM8_OC5_COMP5 0x00000805U
#define LL_COMP_BLANKINGSRC_TIM8_OC5_COMP6 0x00000806U
#define LL_COMP_BLANKINGSRC_TIM8_OC5_COMP7 0x00000807U
#define LL_COMP_BLANKINGSRC_TIM15_OC1 0x00001501U
#define LL_COMP_BLANKINGSRC_TIM15_OC1_COMP4 0x00001504U
#define LL_COMP_BLANKINGSRC_TIM15_OC2_COMP6 0x00001506U
#define LL_COMP_BLANKINGSRC_TIM15_OC2_COMP7 0x00001507U
#define LL_COMP_BLANKINGSRC_TIM20_OC5 0x00002005U


// LL_COMP_DeInit() refuses while the lock bit is set, and resets the control register of this comparator otherwise. Each call is
// recorded, so a test can see which comparator was reset.
inline std::vector<const COMP_TypeDef *> simCompDeInitCalls;

inline ErrorStatus LL_COMP_DeInit(COMP_TypeDef *COMPx) {
	simCompDeInitCalls.push_back(COMPx);
	if ((COMPx->CSR & COMP_CSR_LOCK) != 0) {
		return ERROR;
	}

	COMPx->CSR = 0;
	return SUCCESS;
}

inline ErrorStatus LL_COMP_Init(COMP_TypeDef *, const LL_COMP_InitTypeDef *) { return SUCCESS; }
inline uint32 LL_COMP_IsEnabled(const COMP_TypeDef *COMPx) { return (COMPx->CSR & COMP_CSR_EN) != 0; }
inline uint32 LL_COMP_IsLocked(const COMP_TypeDef *COMPx) { return (COMPx->CSR & COMP_CSR_LOCK) != 0; }

// A locked register ignores the writes of the enable bit, as the hardware does.
inline void LL_COMP_Enable(COMP_TypeDef *COMPx) {
	if (!LL_COMP_IsLocked(COMPx)) {
		COMPx->CSR |= COMP_CSR_EN;
	}
}

inline void LL_COMP_Disable(COMP_TypeDef *COMPx) {
	if (!LL_COMP_IsLocked(COMPx)) {
		COMPx->CSR &= ~COMP_CSR_EN;
	}
}

inline void LL_COMP_Lock(COMP_TypeDef *COMPx) { COMPx->CSR |= COMP_CSR_LOCK; }
inline uint32 LL_COMP_ReadOutputLevel(const COMP_TypeDef *) { return 0; }
inline void LL_COMP_SetInputPlus(COMP_TypeDef *, uint32) { }
inline void LL_COMP_SetInputMinus(COMP_TypeDef *, uint32) { }
inline void LL_COMP_SetInputHysteresis(COMP_TypeDef *, uint32) { }
inline void LL_COMP_SetOutputPolarity(COMP_TypeDef *, uint32) { }
inline void LL_COMP_SetOutputBlankingSource(COMP_TypeDef *, uint32) { }


// The EXTI lines of the comparators. Lines 0 to 31 are the first bank and lines 32 to 63 the second. Each EXTI function sets or
// clears the bits of its line in the register it names.
#define LL_EXTI_LINE_21 (0x1U << 21)
#define LL_EXTI_LINE_22 (0x1U << 22)
#define LL_EXTI_LINE_29 (0x1U << 29)
#define LL_EXTI_LINE_30 (0x1U << 30)
#define LL_EXTI_LINE_31 (0x1U << 31)
#define LL_EXTI_LINE_32 (0x1U << 0)
#define LL_EXTI_LINE_33 (0x1U << 1)

struct SimExtiRegisters {
	uint32 interrupt[2] = { 0, 0 };
	uint32 event[2] = { 0, 0 };
	uint32 rising[2] = { 0, 0 };
	uint32 falling[2] = { 0, 0 };
	uint32 pending[2] = { 0, 0 };
};

inline SimExtiRegisters simExti;

inline void LL_EXTI_EnableIT_0_31(uint32 ExtiLine) { simExti.interrupt[0] |= ExtiLine; }
inline void LL_EXTI_EnableIT_32_63(uint32 ExtiLine) { simExti.interrupt[1] |= ExtiLine; }
inline void LL_EXTI_DisableIT_0_31(uint32 ExtiLine) { simExti.interrupt[0] &= ~ExtiLine; }
inline void LL_EXTI_DisableIT_32_63(uint32 ExtiLine) { simExti.interrupt[1] &= ~ExtiLine; }
inline void LL_EXTI_EnableEvent_0_31(uint32 ExtiLine) { simExti.event[0] |= ExtiLine; }
inline void LL_EXTI_EnableEvent_32_63(uint32 ExtiLine) { simExti.event[1] |= ExtiLine; }
inline void LL_EXTI_DisableEvent_0_31(uint32 ExtiLine) { simExti.event[0] &= ~ExtiLine; }
inline void LL_EXTI_DisableEvent_32_63(uint32 ExtiLine) { simExti.event[1] &= ~ExtiLine; }
inline void LL_EXTI_EnableRisingTrig_0_31(uint32 ExtiLine) { simExti.rising[0] |= ExtiLine; }
inline void LL_EXTI_EnableRisingTrig_32_63(uint32 ExtiLine) { simExti.rising[1] |= ExtiLine; }
inline void LL_EXTI_DisableRisingTrig_0_31(uint32 ExtiLine) { simExti.rising[0] &= ~ExtiLine; }
inline void LL_EXTI_DisableRisingTrig_32_63(uint32 ExtiLine) { simExti.rising[1] &= ~ExtiLine; }
inline void LL_EXTI_EnableFallingTrig_0_31(uint32 ExtiLine) { simExti.falling[0] |= ExtiLine; }
inline void LL_EXTI_EnableFallingTrig_32_63(uint32 ExtiLine) { simExti.falling[1] |= ExtiLine; }
inline void LL_EXTI_DisableFallingTrig_0_31(uint32 ExtiLine) { simExti.falling[0] &= ~ExtiLine; }
inline void LL_EXTI_DisableFallingTrig_32_63(uint32 ExtiLine) { simExti.falling[1] &= ~ExtiLine; }
inline uint32 LL_EXTI_IsActiveFlag_0_31(uint32 ExtiLine) { return simExti.pending[0] & ExtiLine; }
inline uint32 LL_EXTI_IsActiveFlag_32_63(uint32 ExtiLine) { return simExti.pending[1] & ExtiLine; }
inline void LL_EXTI_ClearFlag_0_31(uint32 ExtiLine) { simExti.pending[0] &= ~ExtiLine; }
inline void LL_EXTI_ClearFlag_32_63(uint32 ExtiLine) { simExti.pending[1] &= ~ExtiLine; }
