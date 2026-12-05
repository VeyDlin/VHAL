#pragma once
// Register model of the GPIO, AFIO, EXTI and clock calls that the STM32F1 GPIO port reaches, for the host tests. The names and the
// encodings are the F1 LL ones (stm32f1xx_ll_gpio.h, stm32f1xx_ll_exti.h): an EXTI line of the AFIO is encoded as the mask of its
// four bits in AFIO_EXTICR and the register index, as in the vendor header. The model keeps the port selection of each EXTI line
// in source[] (the scenarios write it directly), packs the same selection into the four AFIO_EXTICR registers, and records each
// clock enable and each LL_GPIO_Init call, so a test can see what the port wrote and in which order. A test includes this header
// before its port header.
#include <VHAL.h>


struct GPIO_TypeDef {
	uint32 unused = 0;
};


inline GPIO_TypeDef simGpioA;
inline GPIO_TypeDef simGpioB;
inline GPIO_TypeDef simGpioC;
inline GPIO_TypeDef simGpioD;
inline GPIO_TypeDef simGpioE;
inline GPIO_TypeDef simGpioF;
inline GPIO_TypeDef simGpioG;
#define GPIOA (&simGpioA)
#define GPIOB (&simGpioB)
#define GPIOC (&simGpioC)
#define GPIOD (&simGpioD)
#define GPIOE (&simGpioE)
#define GPIOF (&simGpioF)
#define GPIOG (&simGpioG)


typedef enum {
	SUCCESS = 0,
	ERROR = 1
} ErrorStatus;


// The F1 LL_GPIO_InitTypeDef has five fields: the F1 has no alternate-function number in the pin configuration.
struct LL_GPIO_InitTypeDef {
	uint32 Pin;
	uint32 Mode;
	uint32 Speed;
	uint32 OutputType;
	uint32 Pull;
};


// The mode values are the CNF and MODE bits of CRL and CRH, as the vendor header has them.
#define LL_GPIO_MODE_ANALOG         0x00000000u
#define LL_GPIO_MODE_FLOATING       0x00000004u
#define LL_GPIO_MODE_INPUT          0x00000008u
#define LL_GPIO_MODE_OUTPUT         0x00000001u
#define LL_GPIO_MODE_ALTERNATE      0x0000000Au
#define LL_GPIO_SPEED_FREQ_LOW      0x00000002u
#define LL_GPIO_SPEED_FREQ_MEDIUM   0x00000001u
#define LL_GPIO_SPEED_FREQ_HIGH     0x00000003u
#define LL_GPIO_OUTPUT_PUSHPULL     0x00000000u
#define LL_GPIO_OUTPUT_OPENDRAIN    0x00000004u
#define LL_GPIO_PULL_DOWN           0x00000000u
#define LL_GPIO_PULL_UP             0x00000001u


// The clock enables of the RCC_APB2ENR bits. The GPIO ports hang on APB2 on the F1, and so does AFIO.
#define LL_APB2_GRP1_PERIPH_AFIO    (1u << 0)
#define LL_APB2_GRP1_PERIPH_GPIOA   (1u << 2)
#define LL_APB2_GRP1_PERIPH_GPIOB   (1u << 3)
#define LL_APB2_GRP1_PERIPH_GPIOC   (1u << 4)
#define LL_APB2_GRP1_PERIPH_GPIOD   (1u << 5)
#define LL_APB2_GRP1_PERIPH_GPIOE   (1u << 6)
#define LL_APB2_GRP1_PERIPH_GPIOF   (1u << 7)
#define LL_APB2_GRP1_PERIPH_GPIOG   (1u << 8)


// The AFIO port selection of the EXTI lines. LL_GPIO_AF_EXTI_PORTx is the value of the four-bit field, and the port index of the
// scenarios' LL_EXTI_CONFIG_PORTx names.
#define LL_GPIO_AF_EXTI_PORTA       0U
#define LL_GPIO_AF_EXTI_PORTB       1U
#define LL_GPIO_AF_EXTI_PORTC       2U
#define LL_GPIO_AF_EXTI_PORTD       3U
#define LL_GPIO_AF_EXTI_PORTE       4U
#define LL_GPIO_AF_EXTI_PORTF       5U
#define LL_GPIO_AF_EXTI_PORTG       6U

#define LL_EXTI_CONFIG_PORTA        LL_GPIO_AF_EXTI_PORTA
#define LL_EXTI_CONFIG_PORTB        LL_GPIO_AF_EXTI_PORTB
#define LL_EXTI_CONFIG_PORTC        LL_GPIO_AF_EXTI_PORTC
#define LL_EXTI_CONFIG_PORTD        LL_GPIO_AF_EXTI_PORTD
#define LL_EXTI_CONFIG_PORTE        LL_GPIO_AF_EXTI_PORTE
#define LL_EXTI_CONFIG_PORTF        LL_GPIO_AF_EXTI_PORTF
#define LL_EXTI_CONFIG_PORTG        LL_GPIO_AF_EXTI_PORTG

// The line encodings: the low byte is the AFIO_EXTICR register, the high half is the mask of the four bits of the line.
#define LL_GPIO_AF_EXTI_LINE0       (0x000FU << 16U | 0U)
#define LL_GPIO_AF_EXTI_LINE1       (0x00F0U << 16U | 0U)
#define LL_GPIO_AF_EXTI_LINE2       (0x0F00U << 16U | 0U)
#define LL_GPIO_AF_EXTI_LINE3       (0xF000U << 16U | 0U)
#define LL_GPIO_AF_EXTI_LINE4       (0x000FU << 16U | 1U)
#define LL_GPIO_AF_EXTI_LINE5       (0x00F0U << 16U | 1U)
#define LL_GPIO_AF_EXTI_LINE6       (0x0F00U << 16U | 1U)
#define LL_GPIO_AF_EXTI_LINE7       (0xF000U << 16U | 1U)
#define LL_GPIO_AF_EXTI_LINE8       (0x000FU << 16U | 2U)
#define LL_GPIO_AF_EXTI_LINE9       (0x00F0U << 16U | 2U)
#define LL_GPIO_AF_EXTI_LINE10      (0x0F00U << 16U | 2U)
#define LL_GPIO_AF_EXTI_LINE11      (0xF000U << 16U | 2U)
#define LL_GPIO_AF_EXTI_LINE12      (0x000FU << 16U | 3U)
#define LL_GPIO_AF_EXTI_LINE13      (0x00F0U << 16U | 3U)
#define LL_GPIO_AF_EXTI_LINE14      (0x0F00U << 16U | 3U)
#define LL_GPIO_AF_EXTI_LINE15      (0xF000U << 16U | 3U)


// The model of the EXTI block and of the AFIO_EXTICR registers.
struct SimExti {
	uint32 imr = 0;
	uint32 emr = 0;
	uint32 rtsr = 0;
	uint32 ftsr = 0;
	uint32 rpr = 0;
	uint32 fpr = 0;
	uint32 source[16] = {};
	uint32 exticr[4] = {};
};


inline SimExti simExti;


// The clock enables written, as bits of the RCC_APB2ENR values, and the Init calls in order.
inline uint32 simApb2Clocks = 0;
inline uint32 simApb2ClockWrites = 0;
inline uint32 simInitCalls = 0;
inline LL_GPIO_InitTypeDef simLastInit = {};
inline GPIO_TypeDef *simLastInitPort = nullptr;


inline void LL_APB2_GRP1_EnableClock(uint32 periph) {
	simApb2Clocks |= periph;
	simApb2ClockWrites++;
}


inline ErrorStatus LL_GPIO_Init(GPIO_TypeDef *port, LL_GPIO_InitTypeDef *init) {
	simInitCalls++;
	simLastInit = *init;
	simLastInitPort = port;
	return SUCCESS;
}


// The pin mode and pull of the last call, and the number of pull writes, which a test reads.
inline uint32 simLastPinMode = 0;
inline uint32 simLastPinPull = 0;
inline uint32 simPullWrites = 0;


inline void LL_GPIO_SetPinPull(GPIO_TypeDef *, uint32, uint32 pull) {
	simLastPinPull = pull;
	simPullWrites++;
}


inline void LL_GPIO_SetPinMode(GPIO_TypeDef *, uint32, uint32 mode) {
	simLastPinMode = mode;
}
inline uint32 LL_GPIO_IsOutputPinSet(GPIO_TypeDef *, uint32) { return 0; }
inline uint32 LL_GPIO_IsInputPinSet(GPIO_TypeDef *, uint32) { return 0; }
inline void LL_GPIO_SetOutputPin(GPIO_TypeDef *, uint32) { }
inline void LL_GPIO_ResetOutputPin(GPIO_TypeDef *, uint32) { }
inline void LL_GPIO_TogglePin(GPIO_TypeDef *, uint32) { }


// The EXTI line number of an AFIO encoding: the register index times four, plus the field index of the mask.
inline uint32 SimExtiLineOf(uint32 line) {
	uint32 mask = line >> 16U;
	uint32 position = 0;
	while (position < 16 && (mask & (1U << position)) == 0) {
		position++;
	}

	return (line & 0xFFU) * 4U + position / 4U;
}


inline void LL_GPIO_AF_SetEXTISource(uint32 port, uint32 line) {
	uint32 mask = line >> 16U;
	uint32 position = 0;
	while (position < 16 && (mask & (1U << position)) == 0) {
		position++;
	}

	uint32 reg = line & 0xFFU;
	simExti.exticr[reg] = (simExti.exticr[reg] & ~mask) | (port << position);
	simExti.source[SimExtiLineOf(line)] = port;
}


inline uint32 LL_GPIO_AF_GetEXTISource(uint32 line) {
	return simExti.source[SimExtiLineOf(line)];
}


inline uint32 LL_EXTI_IsEnabledIT_0_31(uint32 l) { return (simExti.imr & l) == l ? 1u : 0u; }
inline uint32 LL_EXTI_IsEnabledEvent_0_31(uint32 l) { return (simExti.emr & l) == l ? 1u : 0u; }
inline uint32 LL_EXTI_IsEnabledRisingTrig_0_31(uint32 l) { return (simExti.rtsr & l) == l ? 1u : 0u; }
inline uint32 LL_EXTI_IsEnabledFallingTrig_0_31(uint32 l) { return (simExti.ftsr & l) == l ? 1u : 0u; }
inline uint32 LL_EXTI_IsActiveFlag_0_31(uint32 l) { return ((simExti.rpr | simExti.fpr) & l) != 0 ? 1u : 0u; }
inline void LL_EXTI_ClearFlag_0_31(uint32 l) { simExti.rpr &= ~l; simExti.fpr &= ~l; }
inline void LL_EXTI_EnableIT_0_31(uint32 l) { simExti.imr |= l; }
inline void LL_EXTI_DisableIT_0_31(uint32 l) { simExti.imr &= ~l; }
inline void LL_EXTI_EnableEvent_0_31(uint32 l) { simExti.emr |= l; }
inline void LL_EXTI_DisableEvent_0_31(uint32 l) { simExti.emr &= ~l; }
inline void LL_EXTI_EnableRisingTrig_0_31(uint32 l) { simExti.rtsr |= l; }
inline void LL_EXTI_DisableRisingTrig_0_31(uint32 l) { simExti.rtsr &= ~l; }
inline void LL_EXTI_EnableFallingTrig_0_31(uint32 l) { simExti.ftsr |= l; }
inline void LL_EXTI_DisableFallingTrig_0_31(uint32 l) { simExti.ftsr &= ~l; }


// The line numbers of the scenarios, and the vector flags the EXTI model reads: the pending bits are rpr and fpr.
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
