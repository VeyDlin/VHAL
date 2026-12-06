#pragma once
// Register model of the G0 GPIO ports and of the EXTI lines for the host tests (RM0444, the GPIO and EXTI sections). It has the
// MODER, OTYPER, PUPDR, ODR, IDR and AFR registers of each port, the EXTI interrupt, event, trigger and pending bits, and the
// EXTI source of each line, with the LL names that GPIOAdapterG0.h reaches and nothing else. The pins are bit masks, as the
// adapter passes them, and the model turns a mask into its register index. The port selection of a line is kept in source[].
#include <VHAL.h>
#include <cstdint>


// Pin modes, as the MODER field holds them.
#define LL_GPIO_MODE_INPUT                  0x00000000U
#define LL_GPIO_MODE_OUTPUT                 0x00000001U
#define LL_GPIO_MODE_ALTERNATE              0x00000002U
#define LL_GPIO_MODE_ANALOG                 0x00000003U

#define LL_GPIO_SPEED_FREQ_LOW              0x00000000U
#define LL_GPIO_SPEED_FREQ_MEDIUM           0x00000001U
#define LL_GPIO_SPEED_FREQ_HIGH             0x00000002U
#define LL_GPIO_SPEED_FREQ_VERY_HIGH        0x00000003U

#define LL_GPIO_OUTPUT_PUSHPULL             0x00000000U
#define LL_GPIO_OUTPUT_OPENDRAIN            0x00000001U

#define LL_GPIO_PULL_NO                     0x00000000U
#define LL_GPIO_PULL_UP                     0x00000001U
#define LL_GPIO_PULL_DOWN                   0x00000002U


// Port selections of the EXTI_EXTICR field, and the line indices the adapter passes.
#define LL_EXTI_CONFIG_PORTA                0x00000000U
#define LL_EXTI_CONFIG_PORTB                0x00000001U
#define LL_EXTI_CONFIG_PORTC                0x00000002U
#define LL_EXTI_CONFIG_PORTD                0x00000003U
#define LL_EXTI_CONFIG_PORTE                0x00000004U
#define LL_EXTI_CONFIG_PORTF                0x00000005U

#define LL_EXTI_CONFIG_LINE0                0x00000000U
#define LL_EXTI_CONFIG_LINE1                0x00000001U
#define LL_EXTI_CONFIG_LINE2                0x00000002U
#define LL_EXTI_CONFIG_LINE3                0x00000003U
#define LL_EXTI_CONFIG_LINE4                0x00000004U
#define LL_EXTI_CONFIG_LINE5                0x00000005U
#define LL_EXTI_CONFIG_LINE6                0x00000006U
#define LL_EXTI_CONFIG_LINE7                0x00000007U
#define LL_EXTI_CONFIG_LINE8                0x00000008U
#define LL_EXTI_CONFIG_LINE9                0x00000009U
#define LL_EXTI_CONFIG_LINE10               0x0000000AU
#define LL_EXTI_CONFIG_LINE11               0x0000000BU
#define LL_EXTI_CONFIG_LINE12               0x0000000CU
#define LL_EXTI_CONFIG_LINE13               0x0000000DU
#define LL_EXTI_CONFIG_LINE14               0x0000000EU
#define LL_EXTI_CONFIG_LINE15               0x0000000FU


// Peripheral clock enables, as LL_IOP_GRP1_EnableClock takes them.
#define LL_IOP_GRP1_PERIPH_GPIOA            (1U << 0)
#define LL_IOP_GRP1_PERIPH_GPIOB            (1U << 1)
#define LL_IOP_GRP1_PERIPH_GPIOC            (1U << 2)
#define LL_IOP_GRP1_PERIPH_GPIOD            (1U << 3)
#define LL_IOP_GRP1_PERIPH_GPIOE            (1U << 4)
#define LL_IOP_GRP1_PERIPH_GPIOF            (1U << 5)


typedef enum {
	SUCCESS = 0,
	ERROR = 1
} ErrorStatus;


struct GPIO_TypeDef {
	uint32 MODER = 0;
	uint32 OTYPER = 0;
	uint32 PUPDR = 0;
	uint32 ODR = 0;
	uint32 IDR = 0;
	uint32 AFR[2] = {};
};


struct LL_GPIO_InitTypeDef {
	uint32 Pin;
	uint32 Mode;
	uint32 Speed;
	uint32 OutputType;
	uint32 Pull;
	uint32 Alternate;
};


// Two ports, GPIOA and GPIOB, so a test can check that a pin reset leaves the other port alone.
inline GPIO_TypeDef simGpioA;
inline GPIO_TypeDef simGpioB;
#define GPIOA (&simGpioA)
#define GPIOB (&simGpioB)


// The EXTI block: the interrupt, event and trigger enables, the pending bits, and the port that each line selects.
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


// The index of a pin from its mask, the lowest set bit.
inline uint32 SimPinIndex(uint32 pin) {
	uint32 index = 0;
	while (index < 16 && ((pin >> index) & 1U) == 0) {
		index++;
	}
	return index;
}


inline void LL_IOP_GRP1_EnableClock(uint32) { }


inline ErrorStatus LL_GPIO_Init(GPIO_TypeDef *port, const LL_GPIO_InitTypeDef *init) {
	uint32 index = SimPinIndex(init->Pin);
	uint32 bits = index * 2U;

	port->MODER = (port->MODER & ~(3U << bits)) | (init->Mode << bits);
	port->OTYPER = (port->OTYPER & ~(1U << index)) | (init->OutputType << index);
	port->PUPDR = (port->PUPDR & ~(3U << bits)) | (init->Pull << bits);
	port->AFR[index / 8U] = (port->AFR[index / 8U] & ~(0xFU << ((index % 8U) * 4U))) | (init->Alternate << ((index % 8U) * 4U));
	return SUCCESS;
}


inline void LL_GPIO_SetPinMode(GPIO_TypeDef *port, uint32 pin, uint32 mode) {
	uint32 bits = SimPinIndex(pin) * 2U;
	port->MODER = (port->MODER & ~(3U << bits)) | (mode << bits);
}


inline void LL_GPIO_SetPinPull(GPIO_TypeDef *port, uint32 pin, uint32 pull) {
	uint32 bits = SimPinIndex(pin) * 2U;
	port->PUPDR = (port->PUPDR & ~(3U << bits)) | (pull << bits);
}


inline void LL_GPIO_SetPinOutputType(GPIO_TypeDef *port, uint32 pin, uint32 type) {
	uint32 index = SimPinIndex(pin);
	port->OTYPER = (port->OTYPER & ~(1U << index)) | (type << index);
}


inline void LL_GPIO_SetOutputPin(GPIO_TypeDef *port, uint32 pin) { port->ODR |= pin; }
inline void LL_GPIO_ResetOutputPin(GPIO_TypeDef *port, uint32 pin) { port->ODR &= ~pin; }
inline void LL_GPIO_TogglePin(GPIO_TypeDef *port, uint32 pin) { port->ODR ^= pin; }
inline uint32 LL_GPIO_IsOutputPinSet(GPIO_TypeDef *port, uint32 pin) { return (port->ODR & pin) != 0 ? 1U : 0U; }
inline uint32 LL_GPIO_IsInputPinSet(GPIO_TypeDef *port, uint32 pin) { return (port->IDR & pin) != 0 ? 1U : 0U; }


inline uint32 LL_EXTI_GetEXTISource(uint32 line) { return simExti.source[line]; }
inline void LL_EXTI_SetEXTISource(uint32 port, uint32 line) { simExti.source[line] = port; }

inline uint32 LL_EXTI_IsEnabledIT_0_31(uint32 pin) { return (simExti.imr & pin) != 0 ? 1U : 0U; }
inline uint32 LL_EXTI_IsEnabledEvent_0_31(uint32 pin) { return (simExti.emr & pin) != 0 ? 1U : 0U; }
inline uint32 LL_EXTI_IsEnabledRisingTrig_0_31(uint32 pin) { return (simExti.rtsr & pin) != 0 ? 1U : 0U; }
inline uint32 LL_EXTI_IsEnabledFallingTrig_0_31(uint32 pin) { return (simExti.ftsr & pin) != 0 ? 1U : 0U; }
inline uint32 LL_EXTI_IsActiveRisingFlag_0_31(uint32 pin) { return (simExti.rpr & pin) != 0 ? 1U : 0U; }
inline uint32 LL_EXTI_IsActiveFallingFlag_0_31(uint32 pin) { return (simExti.fpr & pin) != 0 ? 1U : 0U; }

inline void LL_EXTI_EnableIT_0_31(uint32 pin) { simExti.imr |= pin; }
inline void LL_EXTI_DisableIT_0_31(uint32 pin) { simExti.imr &= ~pin; }
inline void LL_EXTI_EnableEvent_0_31(uint32 pin) { simExti.emr |= pin; }
inline void LL_EXTI_DisableEvent_0_31(uint32 pin) { simExti.emr &= ~pin; }
inline void LL_EXTI_EnableRisingTrig_0_31(uint32 pin) { simExti.rtsr |= pin; }
inline void LL_EXTI_DisableRisingTrig_0_31(uint32 pin) { simExti.rtsr &= ~pin; }
inline void LL_EXTI_EnableFallingTrig_0_31(uint32 pin) { simExti.ftsr |= pin; }
inline void LL_EXTI_DisableFallingTrig_0_31(uint32 pin) { simExti.ftsr &= ~pin; }
inline void LL_EXTI_ClearRisingFlag_0_31(uint32 pin) { simExti.rpr &= ~pin; }
inline void LL_EXTI_ClearFallingFlag_0_31(uint32 pin) { simExti.fpr &= ~pin; }
