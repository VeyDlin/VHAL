#pragma once
// The F4 names of the shared GPIO EXTI model: the AHB1 and APB2 clock enables of stm32f4xx_ll_bus.h, and the SYSCFG_EXTI port and
// line selections and the source calls of stm32f4xx_ll_system.h. The flag calls ClearFlag and IsActiveFlag are those of
// stm32f4xx_ll_exti.h. The port and line values are the model's own (GpioExtiVocabulary.h): a line stores its port value, and
// its index selects its source.
#include "GpioExtiSim.h"


#define LL_AHB1_GRP1_PERIPH_GPIOA 0u
#define LL_AHB1_GRP1_PERIPH_GPIOB 1u
#define LL_AHB1_GRP1_PERIPH_GPIOC 2u
#define LL_AHB1_GRP1_PERIPH_GPIOD 3u
#define LL_AHB1_GRP1_PERIPH_GPIOE 4u
#define LL_AHB1_GRP1_PERIPH_GPIOF 5u
#define LL_AHB1_GRP1_PERIPH_GPIOG 6u
#define LL_AHB1_GRP1_PERIPH_GPIOH 7u
#define LL_AHB1_GRP1_PERIPH_GPIOI 8u
#define LL_AHB1_GRP1_PERIPH_GPIOJ 9u
#define LL_AHB1_GRP1_PERIPH_GPIOK 10u
#define LL_APB2_GRP1_PERIPH_SYSCFG 0u

#define LL_SYSCFG_EXTI_PORTA static_cast<uint32>(GpioExtiVocabulary::Port::A)
#define LL_SYSCFG_EXTI_PORTB static_cast<uint32>(GpioExtiVocabulary::Port::B)
#define LL_SYSCFG_EXTI_PORTC static_cast<uint32>(GpioExtiVocabulary::Port::C)
#define LL_SYSCFG_EXTI_PORTD static_cast<uint32>(GpioExtiVocabulary::Port::D)
#define LL_SYSCFG_EXTI_PORTE static_cast<uint32>(GpioExtiVocabulary::Port::E)
#define LL_SYSCFG_EXTI_PORTF static_cast<uint32>(GpioExtiVocabulary::Port::F)
#define LL_SYSCFG_EXTI_PORTG static_cast<uint32>(GpioExtiVocabulary::Port::G)
#define LL_SYSCFG_EXTI_PORTH static_cast<uint32>(GpioExtiVocabulary::Port::H)
#define LL_SYSCFG_EXTI_PORTI static_cast<uint32>(GpioExtiVocabulary::Port::I)
#define LL_SYSCFG_EXTI_PORTJ static_cast<uint32>(GpioExtiVocabulary::Port::J)
#define LL_SYSCFG_EXTI_PORTK static_cast<uint32>(GpioExtiVocabulary::Port::K)

#define LL_SYSCFG_EXTI_LINE0 0u
#define LL_SYSCFG_EXTI_LINE1 1u
#define LL_SYSCFG_EXTI_LINE2 2u
#define LL_SYSCFG_EXTI_LINE3 3u
#define LL_SYSCFG_EXTI_LINE4 4u
#define LL_SYSCFG_EXTI_LINE5 5u
#define LL_SYSCFG_EXTI_LINE6 6u
#define LL_SYSCFG_EXTI_LINE7 7u
#define LL_SYSCFG_EXTI_LINE8 8u
#define LL_SYSCFG_EXTI_LINE9 9u
#define LL_SYSCFG_EXTI_LINE10 10u
#define LL_SYSCFG_EXTI_LINE11 11u
#define LL_SYSCFG_EXTI_LINE12 12u
#define LL_SYSCFG_EXTI_LINE13 13u
#define LL_SYSCFG_EXTI_LINE14 14u
#define LL_SYSCFG_EXTI_LINE15 15u


inline void LL_AHB1_GRP1_EnableClock(uint32) { }
inline void LL_APB2_GRP1_EnableClock(uint32) { }


inline uint32 LL_SYSCFG_GetEXTISource(uint32 line) { return simExti.source[line]; }
inline void LL_SYSCFG_SetEXTISource(uint32 port, uint32 line) { simExti.source[line] = port; }
inline void LL_EXTI_ClearFlag_0_31(uint32 l) { simExti.rpr &= ~l; simExti.fpr &= ~l; }
inline uint32 LL_EXTI_IsActiveFlag_0_31(uint32 l) { return ((simExti.rpr | simExti.fpr) & l) != 0 ? 1u : 0u; }
