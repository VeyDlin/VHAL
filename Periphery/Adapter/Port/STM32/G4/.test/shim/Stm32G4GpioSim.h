#pragma once
// Register model of the GPIO ports and of the EXTI and SYSCFG port selection of the STM32G4, for the host tests of the G4 GPIO
// adapter. It has the LL names that GPIOAdapterG4.h reaches, with the names and signatures of the G4 LL headers, and nothing else.
// The port and line values of the SYSCFG selection are the model's own: a line stores the value of its port, and its index selects
// its source. Each change of a pin mode or pull is recorded in simPinCalls, so a test can see which pin was touched.
#include <System/System.h>
#include <vector>


struct GPIO_TypeDef {
	uint32 unused = 0;
};


inline GPIO_TypeDef simGpioA;
inline GPIO_TypeDef simGpioB;

#define GPIOA (&simGpioA)
#define GPIOB (&simGpioB)


typedef enum {
  SUCCESS = 0,
  ERROR = !SUCCESS
} ErrorStatus;


typedef struct {
  uint32 Pin;
  uint32 Mode;
  uint32 Speed;
  uint32 OutputType;
  uint32 Pull;
  uint32 Alternate;
} LL_GPIO_InitTypeDef;


#define LL_GPIO_MODE_INPUT            0x00000000U
#define LL_GPIO_MODE_OUTPUT           0x00000001U
#define LL_GPIO_MODE_ALTERNATE        0x00000002U
#define LL_GPIO_MODE_ANALOG           0x00000003U
#define LL_GPIO_SPEED_FREQ_LOW        0x00000000U
#define LL_GPIO_SPEED_FREQ_MEDIUM     0x00000001U
#define LL_GPIO_SPEED_FREQ_HIGH       0x00000002U
#define LL_GPIO_SPEED_FREQ_VERY_HIGH  0x00000003U
#define LL_GPIO_OUTPUT_PUSHPULL       0x00000000U
#define LL_GPIO_OUTPUT_OPENDRAIN      0x00000001U
#define LL_GPIO_PULL_NO               0x00000000U
#define LL_GPIO_PULL_UP               0x00000001U
#define LL_GPIO_PULL_DOWN             0x00000002U


#define LL_AHB2_GRP1_PERIPH_GPIOA 0x00000001U
#define LL_AHB2_GRP1_PERIPH_GPIOB 0x00000002U
#define LL_APB2_GRP1_PERIPH_SYSCFG 0x00000001U

#define LL_SYSCFG_EXTI_PORTA 0U
#define LL_SYSCFG_EXTI_PORTB 1U
#define LL_SYSCFG_EXTI_PORTC 2U
#define LL_SYSCFG_EXTI_PORTD 3U
#define LL_SYSCFG_EXTI_PORTE 4U
#define LL_SYSCFG_EXTI_PORTF 5U
#define LL_SYSCFG_EXTI_PORTG 6U

#define LL_SYSCFG_EXTI_LINE0 0U
#define LL_SYSCFG_EXTI_LINE1 1U
#define LL_SYSCFG_EXTI_LINE2 2U
#define LL_SYSCFG_EXTI_LINE3 3U
#define LL_SYSCFG_EXTI_LINE4 4U
#define LL_SYSCFG_EXTI_LINE5 5U
#define LL_SYSCFG_EXTI_LINE6 6U
#define LL_SYSCFG_EXTI_LINE7 7U
#define LL_SYSCFG_EXTI_LINE8 8U
#define LL_SYSCFG_EXTI_LINE9 9U
#define LL_SYSCFG_EXTI_LINE10 10U
#define LL_SYSCFG_EXTI_LINE11 11U
#define LL_SYSCFG_EXTI_LINE12 12U
#define LL_SYSCFG_EXTI_LINE13 13U
#define LL_SYSCFG_EXTI_LINE14 14U
#define LL_SYSCFG_EXTI_LINE15 15U


// One change of a pin: the port, the pin mask, and the mode or pull value the call wrote.
struct SimPinCall {
	const GPIO_TypeDef *port;
	uint32 pin;
	uint32 value;
	bool isPull;
};


inline std::vector<SimPinCall> simPinCalls;
inline int simInitCount = 0;
inline uint32 simInitMode = 0;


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


inline void LL_AHB2_GRP1_EnableClock(uint32) { }
inline void LL_APB2_GRP1_EnableClock(uint32) { }


inline ErrorStatus LL_GPIO_Init(GPIO_TypeDef *, LL_GPIO_InitTypeDef *init) {
	simInitCount++;
	simInitMode = init->Mode;
	return SUCCESS;
}


inline void LL_GPIO_SetPinPull(GPIO_TypeDef *GPIOx, uint32 Pin, uint32 Pull) {
	simPinCalls.push_back({ GPIOx, Pin, Pull, true });
}


inline void LL_GPIO_SetPinMode(GPIO_TypeDef *GPIOx, uint32 Pin, uint32 Mode) {
	simPinCalls.push_back({ GPIOx, Pin, Mode, false });
}


inline uint32 LL_GPIO_IsOutputPinSet(GPIO_TypeDef *, uint32) { return 0; }
inline uint32 LL_GPIO_IsInputPinSet(GPIO_TypeDef *, uint32) { return 0; }
inline void LL_GPIO_SetOutputPin(GPIO_TypeDef *, uint32) { }
inline void LL_GPIO_ResetOutputPin(GPIO_TypeDef *, uint32) { }
inline void LL_GPIO_TogglePin(GPIO_TypeDef *, uint32) { }


inline uint32 LL_SYSCFG_GetEXTISource(uint32 Line) { return simExti.source[Line]; }
inline void LL_SYSCFG_SetEXTISource(uint32 Port, uint32 Line) { simExti.source[Line] = Port; }


inline uint32 LL_EXTI_IsEnabledIT_0_31(uint32 ExtiLine) { return (simExti.imr & ExtiLine) == ExtiLine ? 1U : 0U; }
inline uint32 LL_EXTI_IsEnabledEvent_0_31(uint32 ExtiLine) { return (simExti.emr & ExtiLine) == ExtiLine ? 1U : 0U; }
inline uint32 LL_EXTI_IsEnabledRisingTrig_0_31(uint32 ExtiLine) { return (simExti.rtsr & ExtiLine) == ExtiLine ? 1U : 0U; }
inline uint32 LL_EXTI_IsEnabledFallingTrig_0_31(uint32 ExtiLine) { return (simExti.ftsr & ExtiLine) == ExtiLine ? 1U : 0U; }
inline void LL_EXTI_EnableIT_0_31(uint32 ExtiLine) { simExti.imr |= ExtiLine; }
inline void LL_EXTI_DisableIT_0_31(uint32 ExtiLine) { simExti.imr &= ~ExtiLine; }
inline void LL_EXTI_EnableEvent_0_31(uint32 ExtiLine) { simExti.emr |= ExtiLine; }
inline void LL_EXTI_DisableEvent_0_31(uint32 ExtiLine) { simExti.emr &= ~ExtiLine; }
inline void LL_EXTI_EnableRisingTrig_0_31(uint32 ExtiLine) { simExti.rtsr |= ExtiLine; }
inline void LL_EXTI_DisableRisingTrig_0_31(uint32 ExtiLine) { simExti.rtsr &= ~ExtiLine; }
inline void LL_EXTI_EnableFallingTrig_0_31(uint32 ExtiLine) { simExti.ftsr |= ExtiLine; }
inline void LL_EXTI_DisableFallingTrig_0_31(uint32 ExtiLine) { simExti.ftsr &= ~ExtiLine; }
inline uint32 LL_EXTI_IsActiveFlag_0_31(uint32 ExtiLine) { return ((simExti.rpr | simExti.fpr) & ExtiLine) != 0 ? 1U : 0U; }
inline void LL_EXTI_ClearFlag_0_31(uint32 ExtiLine) { simExti.rpr &= ~ExtiLine; simExti.fpr &= ~ExtiLine; }
