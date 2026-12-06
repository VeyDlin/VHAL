#pragma once


// ==================== STM32F4 ====================
#if defined(VHAL_STM32_F4)

	#include "stm32f4xx_ll_rcc.h"
	#include "stm32f4xx_ll_bus.h"
	#include "stm32f4xx_ll_system.h"
	#include "stm32f4xx_ll_cortex.h"
	#include "stm32f4xx_ll_utils.h"
	#include "stm32f4xx_ll_pwr.h"
	#include "stm32f4xx_ll_gpio.h"
	#include "stm32f4xx_ll_exti.h"
	#include "cmsis_gcc.h"

	#ifdef VHAL_STM32_F4_UART
		#include "stm32f4xx_ll_usart.h"
	#endif

	#ifdef VHAL_STM32_F4_SPI
		#include "stm32f4xx_ll_spi.h"
	#endif

	#ifdef VHAL_STM32_F4_I2C
		#include "stm32f4xx_ll_i2c.h"
	#endif

	#ifdef VHAL_STM32_F4_TIM
		#include "stm32f4xx_ll_tim.h"
	#endif

	#ifdef VHAL_STM32_F4_ADC
		#include "stm32f4xx_ll_adc.h"
	#endif

	#ifdef VHAL_STM32_F4_DAC
		#include "stm32f4xx_ll_dac.h"
	#endif

	#ifdef VHAL_STM32_F4_DMA
		#include "stm32f4xx_ll_dma.h"
	#endif

	#ifdef VHAL_STM32_F4_IWDG
		#include "stm32f4xx_ll_iwdg.h"
	#endif

	#ifdef VHAL_STM32_F4_RNG
		#include "stm32f4xx_ll_rng.h"
	#endif

	#ifdef VHAL_STM32_F4_RTC
		#include "stm32f4xx_ll_rtc.h"
	#endif

	#if defined(VHAL_STM32_F4_CAN) && defined(CAN1)
		#include "stm32f4xx.h"
	#endif

	#ifdef VHAL_STM32_F4_I2S
		#include "stm32f4xx_ll_spi.h"
	#endif


// ==================== STM32F1 ====================
#elif defined(VHAL_STM32_F1)

	#include "stm32f1xx_ll_rcc.h"
	#include "stm32f1xx_ll_bus.h"
	#include "stm32f1xx_ll_system.h"
	#include "stm32f1xx_ll_cortex.h"
	#include "stm32f1xx_ll_utils.h"
	#include "stm32f1xx_ll_pwr.h"
	#include "stm32f1xx_ll_gpio.h"
	#include "stm32f1xx_ll_exti.h"
	#include "cmsis_gcc.h"

	#ifdef VHAL_STM32_F1_UART
		#include "stm32f1xx_ll_usart.h"
	#endif

	#ifdef VHAL_STM32_F1_SPI
		#include "stm32f1xx_ll_spi.h"
	#endif

	#ifdef VHAL_STM32_F1_I2C
		#include "stm32f1xx_ll_i2c.h"
	#endif

	#ifdef VHAL_STM32_F1_TIM
		#include "stm32f1xx_ll_tim.h"
	#endif

	#ifdef VHAL_STM32_F1_ADC
		#include "stm32f1xx_ll_adc.h"
	#endif

	#if defined(VHAL_STM32_F1_DAC) && defined(DAC)
		#include "stm32f1xx_ll_dac.h"
	#endif

	#ifdef VHAL_STM32_F1_DMA
		#include "stm32f1xx_ll_dma.h"
	#endif

	#ifdef VHAL_STM32_F1_IWDG
		#include "stm32f1xx_ll_iwdg.h"
	#endif

	#ifdef VHAL_STM32_F1_RTC
		#include "stm32f1xx_ll_rtc.h"
	#endif

	#ifdef VHAL_STM32_F1_I2S
		#include "stm32f1xx_ll_spi.h"
	#endif

	#if defined(VHAL_STM32_F1_CAN) && defined(CAN1)
		#include "stm32f1xx.h"
	#endif

	#if defined(VHAL_STM32_F1_USB) && defined(USB)
		#include "stm32f1xx.h"
	#endif


// ==================== STM32G0 ====================
#elif defined(VHAL_STM32_G0)

	#include "stm32g0xx_ll_rcc.h"
	#include "stm32g0xx_ll_bus.h"
	#include "stm32g0xx_ll_system.h"
	#include "stm32g0xx_ll_cortex.h"
	#include "stm32g0xx_ll_utils.h"
	#include "stm32g0xx_ll_pwr.h"
	#include "stm32g0xx_ll_gpio.h"
	#include "stm32g0xx_ll_exti.h"
	#include "cmsis_gcc.h"

	#ifdef VHAL_STM32_G0_UART
		#include "stm32g0xx_ll_usart.h"
		#include "stm32g0xx_ll_lpuart.h"
	#endif

	#ifdef VHAL_STM32_G0_I2C
		#include "stm32g0xx_ll_i2c.h"
	#endif

	#ifdef VHAL_STM32_G0_TIM
		#include "stm32g0xx_ll_tim.h"
	#endif

	#ifdef VHAL_STM32_G0_ADC
		#include "stm32g0xx_ll_adc.h"
	#endif

	#ifdef VHAL_STM32_G0_DAC
		#include "stm32g0xx_ll_dac.h"
	#endif

	#ifdef VHAL_STM32_G0_DMA
		#include "stm32g0xx_ll_dma.h"
	#endif

	#ifdef VHAL_STM32_G0_IWDG
		#include "stm32g0xx_ll_iwdg.h"
	#endif

	#ifdef VHAL_STM32_G0_RNG
		#include "stm32g0xx_ll_rng.h"
	#endif

	#ifdef VHAL_STM32_G0_RTC
		#include "stm32g0xx_ll_rtc.h"
	#endif

	#ifdef VHAL_STM32_G0_COMP
		#include "stm32g0xx_ll_comp.h"
	#endif

	#ifdef VHAL_STM32_G0_SPI
		#include "stm32g0xx_ll_spi.h"
	#endif

	#ifdef VHAL_STM32_G0_I2S
		#include "stm32g0xx_ll_spi.h"
	#endif


// ==================== STM32G4 ====================
#elif defined(VHAL_STM32_G4)

	#include "stm32g4xx_ll_rcc.h"
	#include "stm32g4xx_ll_bus.h"
	#include "stm32g4xx_ll_system.h"
	#include "stm32g4xx_ll_cortex.h"
	#include "stm32g4xx_ll_utils.h"
	#include "stm32g4xx_ll_pwr.h"
	#include "stm32g4xx_ll_gpio.h"
	#include "stm32g4xx_ll_exti.h"
	#include "cmsis_gcc.h"

	#ifdef VHAL_STM32_G4_UART
		#include "stm32g4xx_ll_usart.h"
		#include "stm32g4xx_ll_lpuart.h"
	#endif

	#ifdef VHAL_STM32_G4_TIM
		#include "stm32g4xx_ll_tim.h"
	#endif

	#ifdef VHAL_STM32_G4_ADC
		#include "stm32g4xx_ll_adc.h"
	#endif

	#ifdef VHAL_STM32_G4_DAC
		#include "stm32g4xx_ll_dac.h"
	#endif

	#ifdef VHAL_STM32_G4_COMP
		#include "stm32g4xx_ll_comp.h"
	#endif

	#ifdef VHAL_STM32_G4_IWDG
		#include "stm32g4xx_ll_iwdg.h"
	#endif

	#ifdef VHAL_STM32_G4_RNG
		#include "stm32g4xx_ll_rng.h"
	#endif

	#ifdef VHAL_STM32_G4_RTC
		#include "stm32g4xx_ll_rtc.h"
	#endif

	#ifdef VHAL_STM32_G4_OPAMP
		#include "stm32g4xx_ll_opamp.h"
	#endif

	#ifdef VHAL_STM32_G4_SPI
		#include "stm32g4xx_ll_spi.h"
	#endif

	#ifdef VHAL_STM32_G4_I2S
		#include "stm32g4xx_ll_spi.h"
	#endif

	#ifdef VHAL_STM32_G4_DMA
		#include "stm32g4xx_ll_dma.h"
	#endif

	#ifdef VHAL_STM32_G4_USB
		#include "stm32g4xx.h"
	#endif

#else
	#error "VHAL: Define VHAL_STM32_F1, VHAL_STM32_F4, VHAL_STM32_G0, or VHAL_STM32_G4"
#endif


// A dual-core device (the STM32H7 device headers define DUAL_CORE) shares its memory between two cores: its rings keep acquire and release.
#ifndef DUAL_CORE
	#define VHAL_SINGLE_CORE
#endif


#if defined(USE_FULL_ASSERT)
	#include "stm32_assert.h"
#endif
