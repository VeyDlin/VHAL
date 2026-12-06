#pragma once
// Register model of the G0 comparators COMP1 and COMP2 and of their EXTI lines, for the host tests (RM0444, the COMP chapter).
// It has the CMSIS names of the registers and bits that COMPAdapterG0.h reaches, the LL functions with their vendor signatures,
// and nothing else. The CSR bit names are the vendor's, and their positions are the device's (COMP_CSR_WINMODE at 11, COMP_CSR_WINOUT
// at 14, COMP_CSR_VALUE at 30, COMP_CSR_LOCK at 31). The LL constants that select an input or a mode are the model's own values,
// distinct from one another and within their fields.
// LL_COMP_DeInit is modelled as the vendor writes it: a locked comparator refuses, and an unlocked one has its whole CSR written
// to 0. The call is recorded, so a test can see that the adapter never makes it.
#include <System/System.h>
#include <SimTick.h>
#include <cstdint>
#include <vector>


typedef enum {
	SUCCESS = 0,
	ERROR = 1
} ErrorStatus;


// CSR bits.
#define COMP_CSR_EN_Pos            (0U)
#define COMP_CSR_EN                (1U << COMP_CSR_EN_Pos)
#define COMP_CSR_WINMODE           (1U << 11)
#define COMP_CSR_WINOUT            (1U << 14)
#define COMP_CSR_VALUE             (1U << 30)
#define COMP_CSR_LOCK              (1U << 31)
// Model fields: the configuration calls write these, so a test sees them change. They do not overlap the window bits.
#define COMP_CSR_INMSEL_Msk       (0xFU << 4)
#define COMP_CSR_HYST_Msk         (0x3U << 16)
#define COMP_CSR_INPSEL_Msk       (0x3U << 8)
#define COMP_CSR_POLARITY          (1U << 15)
#define COMP_CSR_PWRMODE_Msk      (0x3U << 18)
#define COMP_CSR_BLANKING_Msk     (0x1FU << 20)

// Clock enable of the SYSCFG block, which holds the comparators.
#define LL_APB2_GRP1_PERIPH_SYSCFG (1U << 0)


struct COMP_TypeDef {
	uint32 CSR = 0;
};


struct LL_COMP_InitTypeDef {
	uint32 PowerMode;
	uint32 InputPlus;
	uint32 InputMinus;
	uint32 InputHysteresis;
	uint32 OutputPolarity;
	uint32 OutputBlankingSource;
};


inline COMP_TypeDef simComp1;
inline COMP_TypeDef simComp2;
#define COMP1 (&simComp1)
#define COMP2 (&simComp2)

// The SYSCFG clock. The tests turn it on, as the BSP does, before the comparator is initialized.
inline uint32 simSyscfgClock = 0;


// The EXTI lines of the comparators and the pending and enable registers the adapter reaches. Each bit is one line.
#define LL_EXTI_LINE_17 (1U << 17)
#define LL_EXTI_LINE_18 (1U << 18)
#define LL_EXTI_LINE_20 (1U << 20)

struct SimExtiRegisters {
	uint32 IMR1 = 0;
	uint32 EMR1 = 0;
	uint32 RTSR1 = 0;
	uint32 FTSR1 = 0;
	uint32 RPR1 = 0;
	uint32 FPR1 = 0;
};

inline SimExtiRegisters simExti;


// Each reset call LL_COMP_DeInit made, in call order. A test that expects no reset of the whole CSR checks this list is empty.
inline std::vector<const COMP_TypeDef *> simCompDeInitCalls;


// Clock check of the SYSCFG block.
inline uint32 LL_APB2_GRP1_IsEnabledClock(uint32 periphs) { return simSyscfgClock & periphs; }


// The output level is the VALUE bit, so a test sets it by hand.
#define LL_COMP_OUTPUT_LEVEL_HIGH   (0x00000001U)
#define LL_COMP_OUTPUT_LEVEL_LOW    (0x00000000U)
inline uint32 LL_COMP_ReadOutputLevel(const COMP_TypeDef *COMPx) {
	return (COMPx->CSR & COMP_CSR_VALUE) != 0 ? LL_COMP_OUTPUT_LEVEL_HIGH : LL_COMP_OUTPUT_LEVEL_LOW;
}


inline uint32 LL_COMP_IsEnabled(const COMP_TypeDef *COMPx) { return (COMPx->CSR & COMP_CSR_EN) != 0 ? 1U : 0U; }
inline void LL_COMP_Enable(COMP_TypeDef *COMPx) { COMPx->CSR |= COMP_CSR_EN; }
inline void LL_COMP_Disable(COMP_TypeDef *COMPx) { COMPx->CSR &= ~COMP_CSR_EN; }
inline uint32 LL_COMP_IsLocked(const COMP_TypeDef *COMPx) { return (COMPx->CSR & COMP_CSR_LOCK) != 0 ? 1U : 0U; }


// The LL constants of the configuration calls. Each value has its own bits in the model, so the tests can tell them apart.
#define LL_COMP_POWERMODE_HIGHSPEED         (0x00000000U)
#define LL_COMP_POWERMODE_MEDIUMSPEED       (0x00040000U)
#define LL_COMP_INPUT_PLUS_IO1              (0x00000000U)
#define LL_COMP_INPUT_PLUS_IO2              (0x00000100U)
#define LL_COMP_INPUT_PLUS_IO3              (0x00000200U)
#define LL_COMP_INPUT_MINUS_1_4VREFINT      (0x00000010U)
#define LL_COMP_INPUT_MINUS_1_2VREFINT      (0x00000020U)
#define LL_COMP_INPUT_MINUS_3_4VREFINT      (0x00000030U)
#define LL_COMP_INPUT_MINUS_VREFINT         (0x00000040U)
#define LL_COMP_INPUT_MINUS_DAC1_CH1        (0x00000050U)
#define LL_COMP_INPUT_MINUS_DAC1_CH2        (0x00000060U)
#define LL_COMP_INPUT_MINUS_IO1             (0x00000070U)
#define LL_COMP_INPUT_MINUS_IO2             (0x00000080U)
#define LL_COMP_INPUT_MINUS_IO3             (0x00000090U)
#define LL_COMP_HYSTERESIS_NONE             (0x00000000U)
#define LL_COMP_HYSTERESIS_LOW              (0x00010000U)
#define LL_COMP_HYSTERESIS_MEDIUM           (0x00020000U)
#define LL_COMP_HYSTERESIS_HIGH             (0x00030000U)
#define LL_COMP_OUTPUTPOL_NONINVERTED       (0x00000000U)
#define LL_COMP_OUTPUTPOL_INVERTED          (COMP_CSR_POLARITY)
#define LL_COMP_BLANKINGSRC_NONE            (0x00000000U)
#define LL_COMP_BLANKINGSRC_TIM1_OC4        (0x00100000U)
#define LL_COMP_BLANKINGSRC_TIM1_OC5        (0x00200000U)
#define LL_COMP_BLANKINGSRC_TIM2_OC3        (0x00400000U)
#define LL_COMP_BLANKINGSRC_TIM3_OC3        (0x00800000U)
#define LL_COMP_BLANKINGSRC_TIM15_OC2       (0x01000000U)
#define LL_COMP_DELAY_STARTUP_US            (80U)
#define LL_COMP_DELAY_VOLTAGE_SCALER_STAB_US (200U)


inline void LL_COMP_SetInputPlus(COMP_TypeDef *COMPx, uint32 InputPlus) {
	COMPx->CSR = (COMPx->CSR & ~COMP_CSR_INPSEL_Msk) | (InputPlus & COMP_CSR_INPSEL_Msk);
}


inline void LL_COMP_SetInputMinus(COMP_TypeDef *COMPx, uint32 InputMinus) {
	COMPx->CSR = (COMPx->CSR & ~COMP_CSR_INMSEL_Msk) | (InputMinus & COMP_CSR_INMSEL_Msk);
}


inline void LL_COMP_SetInputHysteresis(COMP_TypeDef *COMPx, uint32 InputHysteresis) {
	COMPx->CSR = (COMPx->CSR & ~COMP_CSR_HYST_Msk) | (InputHysteresis & COMP_CSR_HYST_Msk);
}


inline void LL_COMP_SetOutputPolarity(COMP_TypeDef *COMPx, uint32 OutputPolarity) {
	COMPx->CSR = (COMPx->CSR & ~COMP_CSR_POLARITY) | (OutputPolarity & COMP_CSR_POLARITY);
}


inline void LL_COMP_SetOutputBlankingSource(COMP_TypeDef *COMPx, uint32 BlankingSource) {
	COMPx->CSR = (COMPx->CSR & ~COMP_CSR_BLANKING_Msk) | (BlankingSource & COMP_CSR_BLANKING_Msk);
}


// Writes the model's fields of the comparator and enables it, as the vendor init does. The window bits are not touched.
inline ErrorStatus LL_COMP_Init(COMP_TypeDef *COMPx, const LL_COMP_InitTypeDef *COMP_InitStruct) {
	LL_COMP_SetInputPlus(COMPx, COMP_InitStruct->InputPlus);
	LL_COMP_SetInputMinus(COMPx, COMP_InitStruct->InputMinus);
	LL_COMP_SetInputHysteresis(COMPx, COMP_InitStruct->InputHysteresis);
	LL_COMP_SetOutputPolarity(COMPx, COMP_InitStruct->OutputPolarity);
	LL_COMP_SetOutputBlankingSource(COMPx, COMP_InitStruct->OutputBlankingSource);
	COMPx->CSR = (COMPx->CSR & ~COMP_CSR_PWRMODE_Msk) | (COMP_InitStruct->PowerMode & COMP_CSR_PWRMODE_Msk);
	return SUCCESS;
}


// The vendor call: a locked comparator refuses, and an unlocked one has its whole CSR written to 0, window bits included.
inline ErrorStatus LL_COMP_DeInit(COMP_TypeDef *COMPx) {
	simCompDeInitCalls.push_back(COMPx);
	if (LL_COMP_IsLocked(COMPx) != 0) {
		return ERROR;
	}

	COMPx->CSR = 0;
	return SUCCESS;
}


// EXTI. The registers are keyed by the line bit; the _0_31 calls are the only ones the comparators use.
inline void LL_EXTI_EnableIT_0_31(uint32 ExtiLine) { simExti.IMR1 |= ExtiLine; }
inline void LL_EXTI_DisableIT_0_31(uint32 ExtiLine) { simExti.IMR1 &= ~ExtiLine; }
inline uint32 LL_EXTI_IsEnabledIT_0_31(uint32 ExtiLine) { return (simExti.IMR1 & ExtiLine) != 0 ? 1U : 0U; }
inline void LL_EXTI_EnableEvent_0_31(uint32 ExtiLine) { simExti.EMR1 |= ExtiLine; }
inline void LL_EXTI_DisableEvent_0_31(uint32 ExtiLine) { simExti.EMR1 &= ~ExtiLine; }
inline void LL_EXTI_EnableRisingTrig_0_31(uint32 ExtiLine) { simExti.RTSR1 |= ExtiLine; }
inline void LL_EXTI_DisableRisingTrig_0_31(uint32 ExtiLine) { simExti.RTSR1 &= ~ExtiLine; }
inline void LL_EXTI_EnableFallingTrig_0_31(uint32 ExtiLine) { simExti.FTSR1 |= ExtiLine; }
inline void LL_EXTI_DisableFallingTrig_0_31(uint32 ExtiLine) { simExti.FTSR1 &= ~ExtiLine; }
inline uint32 LL_EXTI_IsActiveRisingFlag_0_31(uint32 ExtiLine) { return (simExti.RPR1 & ExtiLine) != 0 ? 1U : 0U; }
inline uint32 LL_EXTI_IsActiveFallingFlag_0_31(uint32 ExtiLine) { return (simExti.FPR1 & ExtiLine) != 0 ? 1U : 0U; }
inline void LL_EXTI_ClearRisingFlag_0_31(uint32 ExtiLine) { simExti.RPR1 &= ~ExtiLine; }
inline void LL_EXTI_ClearFallingFlag_0_31(uint32 ExtiLine) { simExti.FPR1 &= ~ExtiLine; }
