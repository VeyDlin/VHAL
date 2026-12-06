#pragma once
// Host model of the EXTI block and of the GPIO calls that the STM32 G0, G4 and F4 GPIO ports reach. It keeps the interrupt
// mask, the event mask, the trigger selection, the pending bits and the port selection of each line, under neutral names
// (GpioExtiVocabulary.h). The rising and falling pending bits are separate registers in the model. Each family's shim
// (GpioExtiShimG0.h, GpioExtiShimG4.h, GpioExtiShimF4.h) maps the LL names of its own headers onto this model, and a test
// includes its family's shim before its port header.
#include <VHAL.h>
#include "GpioExtiVocabulary.h"


struct GPIO_TypeDef {
	uint32 unused = 0;
};


inline GPIO_TypeDef simGpioA;
inline GPIO_TypeDef simGpioB;
#define GPIOA (&simGpioA)
#define GPIOB (&simGpioB)


enum class ErrorStatus { SUCCESS, ERROR };


struct LL_GPIO_InitTypeDef {
	uint32 Pin;
	uint32 Mode;
	uint32 Speed;
	uint32 OutputType;
	uint32 Pull;
	uint32 Alternate;
};


#define LL_GPIO_MODE_INPUT          0u
#define LL_GPIO_MODE_OUTPUT         1u
#define LL_GPIO_MODE_ALTERNATE      2u
#define LL_GPIO_MODE_ANALOG         3u
#define LL_GPIO_SPEED_FREQ_LOW      0u
#define LL_GPIO_SPEED_FREQ_MEDIUM   1u
#define LL_GPIO_SPEED_FREQ_HIGH     2u
#define LL_GPIO_SPEED_FREQ_VERY_HIGH 3u
#define LL_GPIO_OUTPUT_PUSHPULL     0u
#define LL_GPIO_OUTPUT_OPENDRAIN    1u
#define LL_GPIO_PULL_NO             0u
#define LL_GPIO_PULL_UP             1u
#define LL_GPIO_PULL_DOWN           2u


inline LL_GPIO_InitTypeDef simLastInit{};
inline int simInitCount = 0;


inline ErrorStatus LL_GPIO_Init(GPIO_TypeDef *, LL_GPIO_InitTypeDef *init) {
	simLastInit = *init;
	simInitCount++;
	return ErrorStatus::SUCCESS;
}

inline uint32 simLastPinMaskWritten = 0;
inline uint32 simLastPinModeWritten = 0;
inline uint32 simLastPinPullWritten = 0;

inline void LL_GPIO_SetPinOutputType(GPIO_TypeDef *, uint32, uint32) { }
inline void LL_GPIO_SetPinPull(GPIO_TypeDef *, uint32 pinMask, uint32 pull) {
	simLastPinMaskWritten = pinMask;
	simLastPinPullWritten = pull;
}
inline void LL_GPIO_SetPinMode(GPIO_TypeDef *, uint32 pinMask, uint32 mode) {
	simLastPinMaskWritten = pinMask;
	simLastPinModeWritten = mode;
}
inline uint32 LL_GPIO_IsOutputPinSet(GPIO_TypeDef *, uint32) { return 0; }
inline uint32 LL_GPIO_IsInputPinSet(GPIO_TypeDef *, uint32) { return 0; }
inline void LL_GPIO_SetOutputPin(GPIO_TypeDef *, uint32) { }
inline void LL_GPIO_ResetOutputPin(GPIO_TypeDef *, uint32) { }
inline void LL_GPIO_TogglePin(GPIO_TypeDef *, uint32) { }


struct SimExti {
	uint32 imr = 0;
	uint32 emr = 0;
	uint32 rtsr = 0;
	uint32 ftsr = 0;
	uint32 rpr = 0;
	uint32 fpr = 0;
	uint32 source[16] = {};
};


inline SimExti simExti;


inline uint32 LL_EXTI_IsEnabledIT_0_31(uint32 l) { return (simExti.imr & l) == l ? 1u : 0u; }
inline uint32 LL_EXTI_IsEnabledEvent_0_31(uint32 l) { return (simExti.emr & l) == l ? 1u : 0u; }
inline uint32 LL_EXTI_IsEnabledRisingTrig_0_31(uint32 l) { return (simExti.rtsr & l) == l ? 1u : 0u; }
inline uint32 LL_EXTI_IsEnabledFallingTrig_0_31(uint32 l) { return (simExti.ftsr & l) == l ? 1u : 0u; }
inline void LL_EXTI_EnableIT_0_31(uint32 l) { simExti.imr |= l; }
inline void LL_EXTI_DisableIT_0_31(uint32 l) { simExti.imr &= ~l; }
inline void LL_EXTI_EnableEvent_0_31(uint32 l) { simExti.emr |= l; }
inline void LL_EXTI_DisableEvent_0_31(uint32 l) { simExti.emr &= ~l; }
inline void LL_EXTI_EnableRisingTrig_0_31(uint32 l) { simExti.rtsr |= l; }
inline void LL_EXTI_DisableRisingTrig_0_31(uint32 l) { simExti.rtsr &= ~l; }
inline void LL_EXTI_EnableFallingTrig_0_31(uint32 l) { simExti.ftsr |= l; }
inline void LL_EXTI_DisableFallingTrig_0_31(uint32 l) { simExti.ftsr &= ~l; }
