#pragma once
// The G0 names of the shared GPIO EXTI model: the IOP clock enables and the EXTI_CONFIG port and line selections of
// stm32g0xx_ll_bus.h and stm32g0xx_ll_exti.h, and the rising and falling flag calls of stm32g0xx_ll_exti.h. The port and line
// values are the model's own (GpioExtiVocabulary.h): a line stores its port value, and its index selects its source.
#include "GpioExtiSim.h"


#define LL_IOP_GRP1_PERIPH_GPIOA 0u
#define LL_IOP_GRP1_PERIPH_GPIOB 1u
#define LL_IOP_GRP1_PERIPH_GPIOC 2u
#define LL_IOP_GRP1_PERIPH_GPIOD 3u
#define LL_IOP_GRP1_PERIPH_GPIOE 4u
#define LL_IOP_GRP1_PERIPH_GPIOF 5u

#define LL_EXTI_CONFIG_PORTA static_cast<uint32>(GpioExtiVocabulary::Port::A)
#define LL_EXTI_CONFIG_PORTB static_cast<uint32>(GpioExtiVocabulary::Port::B)
#define LL_EXTI_CONFIG_PORTC static_cast<uint32>(GpioExtiVocabulary::Port::C)
#define LL_EXTI_CONFIG_PORTD static_cast<uint32>(GpioExtiVocabulary::Port::D)
#define LL_EXTI_CONFIG_PORTE static_cast<uint32>(GpioExtiVocabulary::Port::E)
#define LL_EXTI_CONFIG_PORTF static_cast<uint32>(GpioExtiVocabulary::Port::F)

#define LL_EXTI_CONFIG_LINE0 0u
#define LL_EXTI_CONFIG_LINE1 1u
#define LL_EXTI_CONFIG_LINE2 2u
#define LL_EXTI_CONFIG_LINE3 3u
#define LL_EXTI_CONFIG_LINE4 4u
#define LL_EXTI_CONFIG_LINE5 5u
#define LL_EXTI_CONFIG_LINE6 6u
#define LL_EXTI_CONFIG_LINE7 7u
#define LL_EXTI_CONFIG_LINE8 8u
#define LL_EXTI_CONFIG_LINE9 9u
#define LL_EXTI_CONFIG_LINE10 10u
#define LL_EXTI_CONFIG_LINE11 11u
#define LL_EXTI_CONFIG_LINE12 12u
#define LL_EXTI_CONFIG_LINE13 13u
#define LL_EXTI_CONFIG_LINE14 14u
#define LL_EXTI_CONFIG_LINE15 15u


inline void LL_IOP_GRP1_EnableClock(uint32) { }


inline uint32 LL_EXTI_GetEXTISource(uint32 line) { return simExti.source[line]; }
inline void LL_EXTI_SetEXTISource(uint32 port, uint32 line) { simExti.source[line] = port; }
inline void LL_EXTI_ClearRisingFlag_0_31(uint32 l) { simExti.rpr &= ~l; }
inline void LL_EXTI_ClearFallingFlag_0_31(uint32 l) { simExti.fpr &= ~l; }
inline uint32 LL_EXTI_IsActiveRisingFlag_0_31(uint32 l) { return (simExti.rpr & l) == l ? 1u : 0u; }
inline uint32 LL_EXTI_IsActiveFallingFlag_0_31(uint32 l) { return (simExti.fpr & l) == l ? 1u : 0u; }
