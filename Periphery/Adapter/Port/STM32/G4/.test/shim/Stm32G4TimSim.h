#pragma once
// Register model of the G4 timers TIM1, TIM2 and TIM8 for the host tests of TIMAdapterG4.h. It has the LL functions, constants
// and register bits that the port reaches, with the vendor names and values, and nothing else. The bit positions are the CMSIS
// ones of the G4 device header. The model is simplified where a test does not observe the difference: the output compare
// fields are modelled for channels 1 to 4 only, LL_TIM_OC_Init() writes the mode only, and the reset state of a register is zero.
// LL_TIM_DeInit() resets the instance it is given and no other, and records each call in simTimDeInitCalls with the enable bits
// of that instance at the moment of the call. The vendor refuses an unknown instance and returns ERROR for it. Every write of BDTR,
// through LL_TIM_WriteReg() or the MOE functions, goes through the LOCK model: the LOCK bits are written only once after an MCU
// reset, and the fields that the LOCK level freezes keep their value.
#include <System/System.h>
#include <vector>


#define TIM_CR1_CEN          (1U << 0U)
#define TIM_CR1_ARPE         (1U << 7U)
#define TIM_CR1_DIR          (1U << 4U)
#define TIM_CR1_CMS_0        (1U << 5U)
#define TIM_CR1_CMS_1        (2U << 5U)
#define TIM_CR1_CMS          (3U << 5U)
#define TIM_CR1_CKD_0        (1U << 8U)
#define TIM_CR1_CKD_1        (2U << 8U)
#define TIM_CR1_CKD          (3U << 8U)
#define TIM_CR2_OIS1         (1U << 8U)
#define TIM_CR2_MMS_0        (1U << 4U)
#define TIM_CR2_MMS_1        (2U << 4U)
#define TIM_CR2_MMS_2        (4U << 4U)
#define TIM_CR2_MMS_3        (1U << 25U)
#define TIM_CR2_MMS          (0x200007U << 4U)
#define TIM_CR2_MMS2_0       (1U << 20U)
#define TIM_CR2_MMS2_1       (2U << 20U)
#define TIM_CR2_MMS2_2       (4U << 20U)
#define TIM_CR2_MMS2_3       (8U << 20U)
#define TIM_CR2_MMS2         (0xFU << 20U)
#define TIM_SMCR_MSM         (1U << 7U)
#define TIM_DIER_UIE         (1U << 0U)
#define TIM_DIER_CC1IE       (1U << 1U)
#define TIM_DIER_CC2IE       (1U << 2U)
#define TIM_DIER_CC3IE       (1U << 3U)
#define TIM_DIER_CC4IE       (1U << 4U)
#define TIM_DIER_COMIE       (1U << 5U)
#define TIM_DIER_TIE         (1U << 6U)
#define TIM_DIER_BIE         (1U << 7U)
#define TIM_DIER_UDE         (1U << 8U)
#define TIM_DIER_CC1DE       (1U << 9U)
#define TIM_DIER_CC2DE       (1U << 10U)
#define TIM_DIER_CC3DE       (1U << 11U)
#define TIM_DIER_CC4DE       (1U << 12U)
#define TIM_DIER_COMDE       (1U << 13U)
#define TIM_DIER_TDE         (1U << 14U)
#define TIM_SR_UIF           (1U << 0U)
#define TIM_SR_CC1IF         (1U << 1U)
#define TIM_SR_CC2IF         (1U << 2U)
#define TIM_SR_CC3IF         (1U << 3U)
#define TIM_SR_CC4IF         (1U << 4U)
#define TIM_SR_COMIF         (1U << 5U)
#define TIM_SR_TIF           (1U << 6U)
#define TIM_SR_BIF           (1U << 7U)
#define TIM_EGR_UG           (1U << 0U)
#define TIM_BDTR_MOE         (1U << 15U)
#define TIM_BDTR_AOE         (1U << 14U)
#define TIM_BDTR_BKP         (1U << 13U)
#define TIM_BDTR_BKE         (1U << 12U)
#define TIM_BDTR_OSSR        (1U << 11U)
#define TIM_BDTR_OSSI        (1U << 10U)
#define TIM_BDTR_LOCK_Pos    8U
#define TIM_BDTR_LOCK        (3U << TIM_BDTR_LOCK_Pos)
#define TIM_BDTR_DTG         0xFFU
#define TIM_BDTR_BKF_Pos     16U
#define TIM_BDTR_BKF         (0xFU << TIM_BDTR_BKF_Pos)
#define TIM_BDTR_BK2F_Pos    20U
#define TIM_BDTR_BK2F        (0xFU << TIM_BDTR_BK2F_Pos)
#define TIM_BDTR_BK2E        (1U << 24U)
#define TIM_BDTR_BK2P        (1U << 25U)

// Break inputs of the instances that have a break, and of those that have a second one, as the device header defines them for
// the instances this shim models. The device header also lists TIM16 and TIM17 for the break, and they are not modelled here.
#define IS_TIM_BREAK_INSTANCE(INSTANCE)    (((INSTANCE) == TIM1)    || \
                                            ((INSTANCE) == TIM8)    || \
                                            ((INSTANCE) == TIM15))
#define IS_TIM_BKIN2_INSTANCE(INSTANCE)    (((INSTANCE) == TIM1)    || \
                                            ((INSTANCE) == TIM8))

// CCMR1 holds channels 1 and 2, CCMR2 holds channels 3 and 4. Channel 2 and channel 4 use the high byte.
#define TIM_CCMR1_CC1S       (3U << 0U)
#define TIM_CCMR1_CC1S_0     (1U << 0U)
#define TIM_CCMR1_CC1S_1     (2U << 0U)
#define TIM_CCMR1_CC2S       (3U << 8U)
#define TIM_CCMR2_CC3S       (3U << 0U)
#define TIM_CCMR2_CC4S       (3U << 8U)
#define TIM_CCMR1_IC1PSC     (3U << 2U)
#define TIM_CCMR1_IC1PSC_0   (1U << 2U)
#define TIM_CCMR1_IC1PSC_1   (2U << 2U)
#define TIM_CCMR1_IC1F       (0xFU << 4U)
#define TIM_CCMR1_IC1F_0     (1U << 4U)
#define TIM_CCMR1_IC1F_1     (2U << 4U)
#define TIM_CCMR1_IC1F_2     (4U << 4U)
#define TIM_CCMR1_IC1F_3     (8U << 4U)
#define TIM_CCMR1_OC1FE      (1U << 2U)
#define TIM_CCMR1_OC1PE      (1U << 3U)
#define TIM_CCMR1_OC1M       (0x1007U << 4U)
#define TIM_CCMR1_OC1M_0     (1U << 4U)
#define TIM_CCMR1_OC1M_1     (2U << 4U)
#define TIM_CCMR1_OC1M_2     (4U << 4U)
#define TIM_CCMR1_OC1M_3     (1U << 16U)
#define TIM_CCMR2_OC3FE      (1U << 2U)
#define TIM_CCMR2_OC3PE      (1U << 3U)
#define TIM_CCMR2_OC3M       (0x1007U << 4U)
#define TIM_CCMR2_OC3M_0     (1U << 4U)
#define TIM_CCMR2_OC3M_1     (2U << 4U)
#define TIM_CCMR2_OC3M_2     (4U << 4U)
#define TIM_CCMR2_OC3M_3     (1U << 16U)

// CCER enables and polarities of the four channels, and the N outputs of the first four.
#define TIM_CCER_CC1E        (1U << 0U)
#define TIM_CCER_CC1P        (1U << 1U)
#define TIM_CCER_CC1NE       (1U << 2U)
#define TIM_CCER_CC1NP       (1U << 3U)
#define TIM_CCER_CC2E        (1U << 4U)
#define TIM_CCER_CC2P        (1U << 5U)
#define TIM_CCER_CC2NE       (1U << 6U)
#define TIM_CCER_CC2NP       (1U << 7U)
#define TIM_CCER_CC3E        (1U << 8U)
#define TIM_CCER_CC3P        (1U << 9U)
#define TIM_CCER_CC3NE       (1U << 10U)
#define TIM_CCER_CC3NP       (1U << 11U)
#define TIM_CCER_CC4E        (1U << 12U)
#define TIM_CCER_CC4P        (1U << 13U)
#define TIM_CCER_CC4NE       (1U << 14U)
#define TIM_CCER_CC4NP       (1U << 15U)
#define TIM_CCER_CC5E        (1U << 16U)
#define TIM_CCER_CC6E        (1U << 20U)

// TISEL selects the input of TI1 to TI4, four bits each.
#define TIM_TISEL_TI1SEL     (0xFU << 0U)
#define TIM_TISEL_TI1SEL_0   (1U << 0U)
#define TIM_TISEL_TI1SEL_1   (2U << 0U)
#define TIM_TISEL_TI1SEL_2   (4U << 0U)
#define TIM_TISEL_TI2SEL     (0xFU << 8U)
#define TIM_TISEL_TI2SEL_0   (1U << 8U)
#define TIM_TISEL_TI2SEL_1   (2U << 8U)
#define TIM_TISEL_TI2SEL_2   (4U << 8U)
#define TIM_TISEL_TI3SEL     (0xFU << 16U)
#define TIM_TISEL_TI3SEL_0   (1U << 16U)
#define TIM_TISEL_TI4SEL     (0xFU << 24U)
#define TIM_TISEL_TI4SEL_0   (1U << 24U)
#define TIM_TISEL_TI4SEL_1   (2U << 24U)


// LL constants, with the values of the vendor header.
#define LL_TIM_CHANNEL_CH1                          TIM_CCER_CC1E
#define LL_TIM_CHANNEL_CH1N                         TIM_CCER_CC1NE
#define LL_TIM_CHANNEL_CH2                          TIM_CCER_CC2E
#define LL_TIM_CHANNEL_CH2N                         TIM_CCER_CC2NE
#define LL_TIM_CHANNEL_CH3                          TIM_CCER_CC3E
#define LL_TIM_CHANNEL_CH3N                         TIM_CCER_CC3NE
#define LL_TIM_CHANNEL_CH4                          TIM_CCER_CC4E
#define LL_TIM_CHANNEL_CH4N                         TIM_CCER_CC4NE
#define LL_TIM_CHANNEL_CH5                          TIM_CCER_CC5E
#define LL_TIM_CHANNEL_CH6                          TIM_CCER_CC6E
#define LL_TIM_COUNTERMODE_UP                       0x00000000U
#define LL_TIM_COUNTERMODE_DOWN                     TIM_CR1_DIR
#define LL_TIM_COUNTERMODE_CENTER_UP                TIM_CR1_CMS_0
#define LL_TIM_COUNTERMODE_CENTER_DOWN              TIM_CR1_CMS_1
#define LL_TIM_COUNTERMODE_CENTER_UP_DOWN           TIM_CR1_CMS
#define LL_TIM_CLOCKDIVISION_DIV1                   0x00000000U
#define LL_TIM_CLOCKDIVISION_DIV2                   TIM_CR1_CKD_0
#define LL_TIM_CLOCKDIVISION_DIV4                   TIM_CR1_CKD_1
#define LL_TIM_OCMODE_FROZEN                        0x00000000U
#define LL_TIM_OCMODE_ACTIVE                        TIM_CCMR1_OC1M_0
#define LL_TIM_OCMODE_INACTIVE                      TIM_CCMR1_OC1M_1
#define LL_TIM_OCMODE_TOGGLE                        (TIM_CCMR1_OC1M_1 | TIM_CCMR1_OC1M_0)
#define LL_TIM_OCMODE_FORCED_INACTIVE               TIM_CCMR1_OC1M_2
#define LL_TIM_OCMODE_FORCED_ACTIVE                 (TIM_CCMR1_OC1M_2 | TIM_CCMR1_OC1M_0)
#define LL_TIM_OCMODE_PWM1                          (TIM_CCMR1_OC1M_2 | TIM_CCMR1_OC1M_1)
#define LL_TIM_OCMODE_PWM2                          (TIM_CCMR1_OC1M_2 | TIM_CCMR1_OC1M_1 | TIM_CCMR1_OC1M_0)
#define LL_TIM_OCMODE_RETRIG_OPM1                   TIM_CCMR1_OC1M_3
#define LL_TIM_OCMODE_RETRIG_OPM2                   (TIM_CCMR1_OC1M_3 | TIM_CCMR1_OC1M_0)
#define LL_TIM_OCMODE_COMBINED_PWM1                 (TIM_CCMR1_OC1M_3 | TIM_CCMR1_OC1M_2)
#define LL_TIM_OCMODE_COMBINED_PWM2                 (TIM_CCMR1_OC1M_3 | TIM_CCMR1_OC1M_0 | TIM_CCMR1_OC1M_2)
#define LL_TIM_OCMODE_ASYMMETRIC_PWM1               (TIM_CCMR1_OC1M_3 | TIM_CCMR1_OC1M_1 | TIM_CCMR1_OC1M_2)
#define LL_TIM_OCMODE_ASYMMETRIC_PWM2               (TIM_CCMR1_OC1M_3 | TIM_CCMR1_OC1M)
#define LL_TIM_OCMODE_ASSYMETRIC_PWM1               LL_TIM_OCMODE_ASYMMETRIC_PWM1
#define LL_TIM_OCMODE_ASSYMETRIC_PWM2               LL_TIM_OCMODE_ASYMMETRIC_PWM2
#define LL_TIM_OCMODE_PULSE_ON_COMPARE              (TIM_CCMR2_OC3M_3 | TIM_CCMR2_OC3M_1)
#define LL_TIM_OCMODE_DIRECTION_OUTPUT              (TIM_CCMR2_OC3M_3 | TIM_CCMR2_OC3M_1 | TIM_CCMR2_OC3M_0)
#define LL_TIM_OCSTATE_DISABLE                      0x00000000U
#define LL_TIM_OCSTATE_ENABLE                       TIM_CCER_CC1E
#define LL_TIM_OCPOLARITY_HIGH                      0x00000000U
#define LL_TIM_OCPOLARITY_LOW                       TIM_CCER_CC1P
#define LL_TIM_OCIDLESTATE_LOW                      0x00000000U
#define LL_TIM_OCIDLESTATE_HIGH                     TIM_CR2_OIS1
#define LL_TIM_TRGO_RESET                           0x00000000U
#define LL_TIM_TRGO_ENABLE                          TIM_CR2_MMS_0
#define LL_TIM_TRGO_UPDATE                          TIM_CR2_MMS_1
#define LL_TIM_TRGO_CC1IF                           (TIM_CR2_MMS_1 | TIM_CR2_MMS_0)
#define LL_TIM_TRGO_OC1REF                          TIM_CR2_MMS_2
#define LL_TIM_TRGO_OC2REF                          (TIM_CR2_MMS_2 | TIM_CR2_MMS_0)
#define LL_TIM_TRGO_OC3REF                          (TIM_CR2_MMS_2 | TIM_CR2_MMS_1)
#define LL_TIM_TRGO_OC4REF                          (TIM_CR2_MMS_2 | TIM_CR2_MMS_1 | TIM_CR2_MMS_0)
#define LL_TIM_TRGO_ENCODERCLK                      TIM_CR2_MMS_3
#define LL_TIM_TRGO2_RESET                          0x00000000U
#define LL_TIM_TRGO2_ENABLE                         TIM_CR2_MMS2_0
#define LL_TIM_TRGO2_UPDATE                         TIM_CR2_MMS2_1
#define LL_TIM_TRGO2_CC1F                           (TIM_CR2_MMS2_1 | TIM_CR2_MMS2_0)
#define LL_TIM_TRGO2_OC1                            TIM_CR2_MMS2_2
#define LL_TIM_TRGO2_OC2                            (TIM_CR2_MMS2_2 | TIM_CR2_MMS2_0)
#define LL_TIM_TRGO2_OC3                            (TIM_CR2_MMS2_2 | TIM_CR2_MMS2_1)
#define LL_TIM_TRGO2_OC4                            (TIM_CR2_MMS2_2 | TIM_CR2_MMS2_1 | TIM_CR2_MMS2_0)
#define LL_TIM_TRGO2_OC5                            TIM_CR2_MMS2_3
#define LL_TIM_TRGO2_OC6                            (TIM_CR2_MMS2_3 | TIM_CR2_MMS2_0)
#define LL_TIM_TRGO2_OC4_RISINGFALLING              (TIM_CR2_MMS2_3 | TIM_CR2_MMS2_1)
#define LL_TIM_TRGO2_OC6_RISINGFALLING              (TIM_CR2_MMS2_3 | TIM_CR2_MMS2_1 | TIM_CR2_MMS2_0)
#define LL_TIM_TRGO2_OC4_RISING_OC6_RISING          (TIM_CR2_MMS2_3 | TIM_CR2_MMS2_2)
#define LL_TIM_TRGO2_OC4_RISING_OC6_FALLING         (TIM_CR2_MMS2_3 | TIM_CR2_MMS2_2 | TIM_CR2_MMS2_0)
#define LL_TIM_TRGO2_OC5_RISING_OC6_RISING          (TIM_CR2_MMS2_3 | TIM_CR2_MMS2_2 | TIM_CR2_MMS2_1)
#define LL_TIM_TRGO2_OC5_RISING_OC6_FALLING         (TIM_CR2_MMS2_3 | TIM_CR2_MMS2_2 | TIM_CR2_MMS2_1 | TIM_CR2_MMS2_0)
#define LL_TIM_ICPSC_DIV1                           0x00000000U
#define LL_TIM_ICPSC_DIV2                           (TIM_CCMR1_IC1PSC_0 << 16U)
#define LL_TIM_ICPSC_DIV4                           (TIM_CCMR1_IC1PSC_1 << 16U)
#define LL_TIM_ICPSC_DIV8                           (TIM_CCMR1_IC1PSC << 16U)
#define LL_TIM_ACTIVEINPUT_DIRECTTI                 (TIM_CCMR1_CC1S_0 << 16U)
#define LL_TIM_ACTIVEINPUT_INDIRECTTI               (TIM_CCMR1_CC1S_1 << 16U)
#define LL_TIM_ACTIVEINPUT_TRC                      (TIM_CCMR1_CC1S << 16U)
#define LL_TIM_IC_FILTER_FDIV1                      0x00000000U
#define LL_TIM_IC_FILTER_FDIV1_N2                   (TIM_CCMR1_IC1F_0 << 16U)
#define LL_TIM_IC_FILTER_FDIV1_N4                   (TIM_CCMR1_IC1F_1 << 16U)
#define LL_TIM_IC_FILTER_FDIV1_N8                   ((TIM_CCMR1_IC1F_1 | TIM_CCMR1_IC1F_0) << 16U)
#define LL_TIM_IC_FILTER_FDIV2_N6                   (TIM_CCMR1_IC1F_2 << 16U)
#define LL_TIM_IC_FILTER_FDIV2_N8                   ((TIM_CCMR1_IC1F_2 | TIM_CCMR1_IC1F_0) << 16U)
#define LL_TIM_IC_FILTER_FDIV4_N6                   ((TIM_CCMR1_IC1F_2 | TIM_CCMR1_IC1F_1) << 16U)
#define LL_TIM_IC_FILTER_FDIV4_N8                   ((TIM_CCMR1_IC1F_2 | TIM_CCMR1_IC1F_1 | TIM_CCMR1_IC1F_0) << 16U)
#define LL_TIM_IC_FILTER_FDIV8_N6                   (TIM_CCMR1_IC1F_3 << 16U)
#define LL_TIM_IC_FILTER_FDIV8_N8                   ((TIM_CCMR1_IC1F_3 | TIM_CCMR1_IC1F_0) << 16U)
#define LL_TIM_IC_FILTER_FDIV16_N5                  ((TIM_CCMR1_IC1F_3 | TIM_CCMR1_IC1F_1) << 16U)
#define LL_TIM_IC_FILTER_FDIV16_N6                  ((TIM_CCMR1_IC1F_3 | TIM_CCMR1_IC1F_1 | TIM_CCMR1_IC1F_0) << 16U)
#define LL_TIM_IC_FILTER_FDIV16_N8                  ((TIM_CCMR1_IC1F_3 | TIM_CCMR1_IC1F_2) << 16U)
#define LL_TIM_IC_FILTER_FDIV32_N5                  ((TIM_CCMR1_IC1F_3 | TIM_CCMR1_IC1F_2 | TIM_CCMR1_IC1F_0) << 16U)
#define LL_TIM_IC_FILTER_FDIV32_N6                  ((TIM_CCMR1_IC1F_3 | TIM_CCMR1_IC1F_2 | TIM_CCMR1_IC1F_1) << 16U)
#define LL_TIM_IC_FILTER_FDIV32_N8                  (TIM_CCMR1_IC1F << 16U)
#define LL_TIM_IC_POLARITY_RISING                   0x00000000U
#define LL_TIM_IC_POLARITY_FALLING                  TIM_CCER_CC1P
#define LL_TIM_IC_POLARITY_BOTHEDGE                 (TIM_CCER_CC1P | TIM_CCER_CC1NP)

// Remap of the timer inputs through TISEL. The values are those of the vendor header for the timers below.
#define LL_TIM_TIM1_TI1_RMP_GPIO                    0x00000000U
#define LL_TIM_TIM1_TI1_RMP_COMP1                   TIM_TISEL_TI1SEL_0
#define LL_TIM_TIM1_TI1_RMP_COMP2                   TIM_TISEL_TI1SEL_1
#define LL_TIM_TIM1_TI1_RMP_COMP3                   (TIM_TISEL_TI1SEL_1 | TIM_TISEL_TI1SEL_0)
#define LL_TIM_TIM1_TI1_RMP_COMP4                   TIM_TISEL_TI1SEL_2
#define LL_TIM_TIM2_TI1_RMP_GPIO                    0x00000000U
#define LL_TIM_TIM2_TI1_RMP_COMP1                   TIM_TISEL_TI1SEL_0
#define LL_TIM_TIM2_TI1_RMP_COMP2                   TIM_TISEL_TI1SEL_1
#define LL_TIM_TIM2_TI1_RMP_COMP3                   (TIM_TISEL_TI1SEL_1 | TIM_TISEL_TI1SEL_0)
#define LL_TIM_TIM2_TI1_RMP_COMP4                   TIM_TISEL_TI1SEL_2
#define LL_TIM_TIM2_TI2_RMP_GPIO                    0x00000000U
#define LL_TIM_TIM2_TI2_RMP_COMP1                   TIM_TISEL_TI2SEL_0
#define LL_TIM_TIM2_TI2_RMP_COMP2                   TIM_TISEL_TI2SEL_1
#define LL_TIM_TIM2_TI2_RMP_COMP3                   (TIM_TISEL_TI2SEL_1 | TIM_TISEL_TI2SEL_0)
#define LL_TIM_TIM2_TI2_RMP_COMP4                   TIM_TISEL_TI2SEL_2
#define LL_TIM_TIM2_TI3_RMP_GPIO                    0x00000000U
#define LL_TIM_TIM2_TI3_RMP_COMP4                   TIM_TISEL_TI3SEL_0
#define LL_TIM_TIM2_TI4_RMP_GPIO                    0x00000000U
#define LL_TIM_TIM2_TI4_RMP_COMP1                   TIM_TISEL_TI4SEL_0
#define LL_TIM_TIM2_TI4_RMP_COMP2                   TIM_TISEL_TI4SEL_1
#define LL_TIM_TIM3_TI1_RMP_GPIO                    0x00000000U
#define LL_TIM_TIM3_TI1_RMP_COMP1                   TIM_TISEL_TI1SEL_0
#define LL_TIM_TIM3_TI1_RMP_COMP2                   TIM_TISEL_TI1SEL_1
#define LL_TIM_TIM3_TI1_RMP_COMP3                   (TIM_TISEL_TI1SEL_1 | TIM_TISEL_TI1SEL_0)
#define LL_TIM_TIM3_TI1_RMP_COMP4                   TIM_TISEL_TI1SEL_2
#define LL_TIM_TIM3_TI2_RMP_GPIO                    0x00000000U
#define LL_TIM_TIM3_TI2_RMP_COMP1                   TIM_TISEL_TI2SEL_0
#define LL_TIM_TIM3_TI2_RMP_COMP2                   TIM_TISEL_TI2SEL_1
#define LL_TIM_TIM3_TI2_RMP_COMP3                   (TIM_TISEL_TI2SEL_1 | TIM_TISEL_TI2SEL_0)
#define LL_TIM_TIM3_TI2_RMP_COMP4                   TIM_TISEL_TI2SEL_2
#define LL_TIM_TIM3_TI3_RMP_GPIO                    0x00000000U
#define LL_TIM_TIM3_TI3_RMP_COMP3                   TIM_TISEL_TI3SEL_0
#define LL_TIM_TIM4_TI1_RMP_GPIO                    0x00000000U
#define LL_TIM_TIM4_TI1_RMP_COMP1                   TIM_TISEL_TI1SEL_0
#define LL_TIM_TIM4_TI1_RMP_COMP2                   TIM_TISEL_TI1SEL_1
#define LL_TIM_TIM4_TI1_RMP_COMP3                   (TIM_TISEL_TI1SEL_1 | TIM_TISEL_TI1SEL_0)
#define LL_TIM_TIM4_TI1_RMP_COMP4                   TIM_TISEL_TI1SEL_2
#define LL_TIM_TIM4_TI2_RMP_GPIO                    0x00000000U
#define LL_TIM_TIM4_TI2_RMP_COMP1                   TIM_TISEL_TI2SEL_0
#define LL_TIM_TIM4_TI2_RMP_COMP2                   TIM_TISEL_TI2SEL_1
#define LL_TIM_TIM4_TI2_RMP_COMP3                   (TIM_TISEL_TI2SEL_1 | TIM_TISEL_TI2SEL_0)
#define LL_TIM_TIM4_TI2_RMP_COMP4                   TIM_TISEL_TI2SEL_2
#define LL_TIM_TIM4_TI3_RMP_GPIO                    0x00000000U
#define LL_TIM_TIM4_TI4_RMP_GPIO                    0x00000000U
#define LL_TIM_TIM8_TI1_RMP_GPIO                    0x00000000U
#define LL_TIM_TIM8_TI1_RMP_COMP1                   TIM_TISEL_TI1SEL_0
#define LL_TIM_TIM8_TI1_RMP_COMP2                   TIM_TISEL_TI1SEL_1
#define LL_TIM_TIM8_TI1_RMP_COMP3                   (TIM_TISEL_TI1SEL_1 | TIM_TISEL_TI1SEL_0)
#define LL_TIM_TIM8_TI1_RMP_COMP4                   TIM_TISEL_TI1SEL_2
#define LL_TIM_TIM15_TI1_RMP_GPIO                   0x00000000U
#define LL_TIM_TIM15_TI1_RMP_LSE                    TIM_TISEL_TI1SEL_0
#define LL_TIM_TIM15_TI1_RMP_COMP1                  TIM_TISEL_TI1SEL_1
#define LL_TIM_TIM15_TI1_RMP_COMP2                  (TIM_TISEL_TI1SEL_1 | TIM_TISEL_TI1SEL_0)
#define LL_TIM_TIM15_TI2_RMP_GPIO                   0x00000000U
#define LL_TIM_TIM15_TI2_RMP_COMP2                  TIM_TISEL_TI2SEL_0
#define LL_TIM_TIM15_TI2_RMP_COMP3                  TIM_TISEL_TI2SEL_1
#define LL_TIM_TIM16_TI1_RMP_GPIO                   0x00000000U
#define LL_TIM_TIM16_TI1_RMP_MCO                    TIM_TISEL_TI1SEL_1
#define LL_TIM_TIM16_TI1_RMP_HSE_32                 (TIM_TISEL_TI1SEL_1 | TIM_TISEL_TI1SEL_0)
#define LL_TIM_TIM16_TI1_RMP_RTC_WK                 TIM_TISEL_TI1SEL_2
#define LL_TIM_TIM16_TI1_RMP_LSE                    (TIM_TISEL_TI1SEL_2 | TIM_TISEL_TI1SEL_0)
#define LL_TIM_TIM16_TI1_RMP_LSI                    (TIM_TISEL_TI1SEL_2 | TIM_TISEL_TI1SEL_1)
#define LL_TIM_TIM17_TI1_RMP_GPIO                   0x00000000U
#define LL_TIM_TIM17_TI1_RMP_MCO                    TIM_TISEL_TI1SEL_1
#define LL_TIM_TIM17_TI1_RMP_HSE_32                 (TIM_TISEL_TI1SEL_1 | TIM_TISEL_TI1SEL_0)
#define LL_TIM_TIM17_TI1_RMP_RTC_WK                 TIM_TISEL_TI1SEL_2
#define LL_TIM_TIM17_TI1_RMP_LSE                    (TIM_TISEL_TI1SEL_2 | TIM_TISEL_TI1SEL_0)
#define LL_TIM_TIM17_TI1_RMP_LSI                    (TIM_TISEL_TI1SEL_2 | TIM_TISEL_TI1SEL_1)


// The instances the model has, as the vendor header names them.
#define TIM1 (&simTim1)
#define TIM2 (&simTim2)
#define TIM8 (&simTim8)
#define TIM15 (&simTim15)
#define IS_TIM_CLOCK_DIVISION_INSTANCE(INSTANCE) (((INSTANCE) == TIM1) || ((INSTANCE) == TIM2) || ((INSTANCE) == TIM8))
#define IS_TIM_TRGO2_INSTANCE(INSTANCE) (((INSTANCE) == TIM1) || ((INSTANCE) == TIM8))
#define LL_TIM_ReadReg(TIMx, REG) ((TIMx)->REG)
#define LL_TIM_WriteReg(TIMx, REG, VALUE) SimTimWriteRegister((TIMx), &TIM_TypeDef::REG, (VALUE))
#define MODIFY_REG(REG, CLEARMASK, SETMASK) ((REG) = (((REG) & ~(CLEARMASK)) | (SETMASK)))


typedef enum {
	SUCCESS = 0x0U,
	ERROR = 0x1U
} ErrorStatus;


struct TIM_TypeDef {
	uint32 CR1 = 0;
	uint32 CR2 = 0;
	uint32 SMCR = 0;
	uint32 DIER = 0;
	uint32 SR = 0;
	uint32 EGR = 0;
	uint32 CCMR1 = 0;
	uint32 CCMR2 = 0;
	uint32 CCER = 0;
	uint32 CNT = 0;
	uint32 PSC = 0;
	uint32 ARR = 0;
	uint32 RCR = 0;
	uint32 CCR1 = 0;
	uint32 CCR2 = 0;
	uint32 CCR3 = 0;
	uint32 CCR4 = 0;
	uint32 BDTR = 0;
	uint32 CCR5 = 0;
	uint32 CCR6 = 0;
	uint32 CCMR3 = 0;
	uint32 DTR2 = 0;
	uint32 ECR = 0;
	uint32 TISEL = 0;
	uint32 AF1 = 0;
	uint32 AF2 = 0;
	uint32 OR = 0;
	uint32 DCR = 0;
	uint32 DMAR = 0;
};


struct LL_TIM_InitTypeDef {
	uint32 Prescaler = 0;
	uint32 CounterMode = 0;
	uint32 Autoreload = 0;
	uint32 ClockDivision = 0;
	uint32 RepetitionCounter = 0;
};


struct LL_TIM_OC_InitTypeDef {
	uint32 OCMode = 0;
	uint32 OCState = 0;
	uint32 OCNState = 0;
	uint32 CompareValue = 0;
	uint32 OCPolarity = 0;
	uint32 OCNPolarity = 0;
	uint32 OCIdleState = 0;
	uint32 OCNIdleState = 0;
};


inline TIM_TypeDef simTim1;
inline TIM_TypeDef simTim2;
inline TIM_TypeDef simTim8;
inline TIM_TypeDef simTim15;


// One call of LL_TIM_DeInit(): the instance it was given, and the enable bits of that instance at the moment of the call. The
// port must have stopped the counter, the interrupts and DMA requests, and the channel outputs before the reset.
struct SimTimDeInitCall {
	const TIM_TypeDef *instance = nullptr;
	uint32 counterEnabled = 0;
	uint32 requestEnables = 0;
	uint32 channelEnables = 0;
	uint32 mainOutputEnable = 0;
};


inline std::vector<SimTimDeInitCall> simTimDeInitCalls;

// A test turns this on to make LL_TIM_DeInit() refuse a known instance. The port cannot reach the refusal with TIM1, TIM2 or
// TIM8, so the switch is the only way to test the port's error branch.
inline bool simTimDeInitFails = false;


// The instances whose BDTR has been written since the last MCU reset. A test clears it to model that reset. LL_TIM_DeInit() does not
// clear it, because RM0440 section 29.6.20 says the LOCK bits can be written only once after an MCU reset.
inline std::vector<const TIM_TypeDef *> simTimBdtrWrittenInstances;


inline bool SimTimBdtrWritten(const TIM_TypeDef *TIMx) {
	for(const TIM_TypeDef *written : simTimBdtrWrittenInstances) {
		if(written == TIMx) {
			return true;
		}
	}
	return false;
}


// The BDTR bits that the LOCK level in the register freezes, as RM0440 section 29.6.20 lists them. Level 1 freezes DTG, BKE, BKP,
// AOE, BK2E, BK2P, BKF and BK2F. Level 2 adds OSSI and OSSR. Level 3 adds no BDTR bit. The LOCK bits are frozen once BDTR has been
// written, and MOE is not frozen at any level.
inline uint32 SimTimBdtrFrozenBits(uint32 word, bool written) {
	uint32 level = (word & TIM_BDTR_LOCK) >> TIM_BDTR_LOCK_Pos;
	uint32 frozen = 0U;

	if(written || level != 0U) {
		frozen |= TIM_BDTR_LOCK;
	}

	if(level >= 1U) {
		frozen |= TIM_BDTR_DTG | TIM_BDTR_BKE | TIM_BDTR_BKP | TIM_BDTR_AOE | TIM_BDTR_BK2E | TIM_BDTR_BK2P | TIM_BDTR_BKF |
			TIM_BDTR_BK2F;
	}

	if(level >= 2U) {
		frozen |= TIM_BDTR_OSSI | TIM_BDTR_OSSR;
	}

	return frozen;
}


// One write of BDTR: the frozen bits keep the register's value, and the other bits take the written value.
inline void SimTimWriteBdtr(TIM_TypeDef *TIMx, uint32 value) {
	bool written = SimTimBdtrWritten(TIMx);
	uint32 frozen = SimTimBdtrFrozenBits(TIMx->BDTR, written);
	TIMx->BDTR = (value & ~frozen) | (TIMx->BDTR & frozen);

	if(!written) {
		simTimBdtrWrittenInstances.push_back(TIMx);
	}
}


// LL_TIM_WriteReg() for every register. Only BDTR has the LOCK model.
inline void SimTimWriteRegister(TIM_TypeDef *TIMx, uint32 TIM_TypeDef::*member, uint32 value) {
	if(member == &TIM_TypeDef::BDTR) {
		SimTimWriteBdtr(TIMx, value);
		return;
	}

	TIMx->*member = value;
}


// Clears every register of one instance. The other instances are not touched.
inline void SimTimResetInstance(TIM_TypeDef *TIMx) {
	*TIMx = TIM_TypeDef{};
}


// The channel index of CCMR1 and CCMR2: 1 for channel 1 up to 4 for channel 4. Channels 5 and 6 are not modelled.
inline uint32 SimTimChannelIndex(uint32 Channel) {
	switch (Channel) {
		case LL_TIM_CHANNEL_CH2: return 2U;
		case LL_TIM_CHANNEL_CH3: return 3U;
		case LL_TIM_CHANNEL_CH4: return 4U;
		default: return 1U;
	}
}


// Channels 1 and 3 sit in the low byte of their register, channels 2 and 4 in the high byte.
inline uint32 SimTimCcmrShift(uint32 Channel) {
	uint32 index = SimTimChannelIndex(Channel);
	return (index == 2U || index == 4U) ? 8U : 0U;
}


inline uint32 *SimTimCcmrRegister(TIM_TypeDef *TIMx, uint32 Channel) {
	uint32 index = SimTimChannelIndex(Channel);
	return (index <= 2U) ? &TIMx->CCMR1 : &TIMx->CCMR2;
}


// Writes a field of one channel's byte. The field is given inside the byte, as the vendor masks are, and the value is shifted to
// the channel.
inline void SimTimWriteCcmrField(TIM_TypeDef *TIMx, uint32 Channel, uint32 fieldMask, uint32 value) {
	uint32 shift = SimTimCcmrShift(Channel);
	uint32 *ccmr = SimTimCcmrRegister(TIMx, Channel);
	*ccmr = (*ccmr & ~(fieldMask << shift)) | ((value << shift) & (fieldMask << shift));
}


inline ErrorStatus LL_TIM_DeInit(const TIM_TypeDef *TIMx) {
	SimTimDeInitCall call;
	call.instance = TIMx;
	call.counterEnabled = TIMx->CR1 & TIM_CR1_CEN;
	call.requestEnables = TIMx->DIER;
	call.channelEnables = TIMx->CCER;
	call.mainOutputEnable = TIMx->BDTR & TIM_BDTR_MOE;
	simTimDeInitCalls.push_back(call);

	if (!simTimDeInitFails && (TIMx == TIM1 || TIMx == TIM2 || TIMx == TIM8 || TIMx == TIM15)) {
		SimTimResetInstance(const_cast<TIM_TypeDef *>(TIMx));
		return SUCCESS;
	}

	return ERROR;
}


inline ErrorStatus LL_TIM_Init(TIM_TypeDef *TIMx, const LL_TIM_InitTypeDef *TIM_InitStruct) {
	TIMx->PSC = TIM_InitStruct->Prescaler;
	TIMx->ARR = TIM_InitStruct->Autoreload;
	TIMx->RCR = TIM_InitStruct->RepetitionCounter;
	TIMx->CR1 = (TIMx->CR1 & ~TIM_CR1_CKD) | TIM_InitStruct->ClockDivision;
	return SUCCESS;
}


inline void LL_TIM_EnableCounter(TIM_TypeDef *TIMx) {
	TIMx->CR1 |= TIM_CR1_CEN;
}


inline void LL_TIM_DisableCounter(TIM_TypeDef *TIMx) {
	TIMx->CR1 &= ~TIM_CR1_CEN;
}


inline void LL_TIM_DisableARRPreload(TIM_TypeDef *TIMx) {
	TIMx->CR1 &= ~TIM_CR1_ARPE;
}


inline void LL_TIM_SetPrescaler(TIM_TypeDef *TIMx, uint32 Prescaler) {
	TIMx->PSC = Prescaler;
}


inline void LL_TIM_SetAutoReload(TIM_TypeDef *TIMx, uint32 AutoReload) {
	TIMx->ARR = AutoReload;
}


inline void LL_TIM_GenerateEvent_UPDATE(TIM_TypeDef *TIMx) {
	TIMx->EGR |= TIM_EGR_UG;
}


inline void LL_TIM_EnableAllOutputs(TIM_TypeDef *TIMx) {
	SimTimWriteBdtr(TIMx, TIMx->BDTR | TIM_BDTR_MOE);
}


inline void LL_TIM_DisableAllOutputs(TIM_TypeDef *TIMx) {
	SimTimWriteBdtr(TIMx, TIMx->BDTR & ~TIM_BDTR_MOE);
}


inline uint32 LL_TIM_GetClockDivision(const TIM_TypeDef *TIMx) {
	return TIMx->CR1 & TIM_CR1_CKD;
}


inline void LL_TIM_DisableMasterSlaveMode(TIM_TypeDef *TIMx) {
	TIMx->SMCR &= ~TIM_SMCR_MSM;
}


inline void LL_TIM_SetTriggerOutput(TIM_TypeDef *TIMx, uint32 TimerSynchronization) {
	MODIFY_REG(TIMx->CR2, TIM_CR2_MMS, TimerSynchronization);
}


inline void LL_TIM_SetTriggerOutput2(TIM_TypeDef *TIMx, uint32 ADCSynchronization) {
	MODIFY_REG(TIMx->CR2, TIM_CR2_MMS2, ADCSynchronization);
}


inline void LL_TIM_SetRemap(TIM_TypeDef *TIMx, uint32 Remap) {
	MODIFY_REG(TIMx->TISEL, (TIM_TISEL_TI1SEL | TIM_TISEL_TI2SEL | TIM_TISEL_TI3SEL | TIM_TISEL_TI4SEL), Remap);
}


inline void LL_TIM_CC_EnableChannel(TIM_TypeDef *TIMx, uint32 Channels) {
	TIMx->CCER |= Channels;
}


inline void LL_TIM_CC_DisableChannel(TIM_TypeDef *TIMx, uint32 Channels) {
	TIMx->CCER &= ~Channels;
}


// Output compare.
inline void LL_TIM_OC_SetMode(TIM_TypeDef *TIMx, uint32 Channel, uint32 Mode) {
	SimTimWriteCcmrField(TIMx, Channel, TIM_CCMR1_OC1M, Mode);
}


inline void LL_TIM_OC_EnablePreload(TIM_TypeDef *TIMx, uint32 Channel) {
	SimTimWriteCcmrField(TIMx, Channel, TIM_CCMR1_OC1PE, TIM_CCMR1_OC1PE);
}


inline void LL_TIM_OC_DisableFast(TIM_TypeDef *TIMx, uint32 Channel) {
	SimTimWriteCcmrField(TIMx, Channel, TIM_CCMR1_OC1FE, 0U);
}


// The mode is written; the enable and polarity bits of the output are not modelled.
inline ErrorStatus LL_TIM_OC_Init(TIM_TypeDef *TIMx, uint32 Channel, const LL_TIM_OC_InitTypeDef *TIM_OC_InitStruct) {
	SimTimWriteCcmrField(TIMx, Channel, TIM_CCMR1_OC1M, TIM_OC_InitStruct->OCMode);
	return SUCCESS;
}


inline void LL_TIM_OC_SetCompareCH1(TIM_TypeDef *TIMx, uint32 CompareValue) {
	TIMx->CCR1 = CompareValue;
}


inline void LL_TIM_OC_SetCompareCH2(TIM_TypeDef *TIMx, uint32 CompareValue) {
	TIMx->CCR2 = CompareValue;
}


inline void LL_TIM_OC_SetCompareCH3(TIM_TypeDef *TIMx, uint32 CompareValue) {
	TIMx->CCR3 = CompareValue;
}


inline void LL_TIM_OC_SetCompareCH4(TIM_TypeDef *TIMx, uint32 CompareValue) {
	TIMx->CCR4 = CompareValue;
}


// Input capture. The active input, prescaler and filter arrive with their value 16 bits up, as the vendor constants define them.
inline void LL_TIM_IC_SetActiveInput(TIM_TypeDef *TIMx, uint32 Channel, uint32 ICActiveInput) {
	SimTimWriteCcmrField(TIMx, Channel, TIM_CCMR1_CC1S, ICActiveInput >> 16U);
}


inline void LL_TIM_IC_SetPrescaler(TIM_TypeDef *TIMx, uint32 Channel, uint32 ICPrescaler) {
	SimTimWriteCcmrField(TIMx, Channel, TIM_CCMR1_IC1PSC, ICPrescaler >> 16U);
}


inline void LL_TIM_IC_SetFilter(TIM_TypeDef *TIMx, uint32 Channel, uint32 ICFilter) {
	SimTimWriteCcmrField(TIMx, Channel, TIM_CCMR1_IC1F, ICFilter >> 16U);
}


// Each channel's polarity bits sit 4 places above those of the channel before: CC2P and CC2NP are at bits 5 and 7.
inline void LL_TIM_IC_SetPolarity(TIM_TypeDef *TIMx, uint32 Channel, uint32 ICPolarity) {
	uint32 shift = (SimTimChannelIndex(Channel) - 1U) * 4U;
	TIMx->CCER = (TIMx->CCER & ~((TIM_CCER_CC1P | TIM_CCER_CC1NP) << shift)) | (ICPolarity << shift);
}


inline uint32 LL_TIM_IC_GetCaptureCH1(const TIM_TypeDef *TIMx) {
	return TIMx->CCR1;
}


inline uint32 LL_TIM_IC_GetCaptureCH2(const TIM_TypeDef *TIMx) {
	return TIMx->CCR2;
}


inline uint32 LL_TIM_IC_GetCaptureCH3(const TIM_TypeDef *TIMx) {
	return TIMx->CCR3;
}


inline uint32 LL_TIM_IC_GetCaptureCH4(const TIM_TypeDef *TIMx) {
	return TIMx->CCR4;
}


// Interrupt and DMA request enables live in DIER.
inline void LL_TIM_EnableIT_UPDATE(TIM_TypeDef *TIMx) { TIMx->DIER |= TIM_DIER_UIE; }
inline void LL_TIM_EnableIT_CC1(TIM_TypeDef *TIMx) { TIMx->DIER |= TIM_DIER_CC1IE; }
inline void LL_TIM_EnableIT_CC2(TIM_TypeDef *TIMx) { TIMx->DIER |= TIM_DIER_CC2IE; }
inline void LL_TIM_EnableIT_CC3(TIM_TypeDef *TIMx) { TIMx->DIER |= TIM_DIER_CC3IE; }
inline void LL_TIM_EnableIT_CC4(TIM_TypeDef *TIMx) { TIMx->DIER |= TIM_DIER_CC4IE; }
inline void LL_TIM_EnableIT_COM(TIM_TypeDef *TIMx) { TIMx->DIER |= TIM_DIER_COMIE; }
inline void LL_TIM_EnableIT_TRIG(TIM_TypeDef *TIMx) { TIMx->DIER |= TIM_DIER_TIE; }
inline void LL_TIM_EnableIT_BRK(TIM_TypeDef *TIMx) { TIMx->DIER |= TIM_DIER_BIE; }

inline void LL_TIM_DisableIT_UPDATE(TIM_TypeDef *TIMx) { TIMx->DIER &= ~TIM_DIER_UIE; }
inline void LL_TIM_DisableIT_CC1(TIM_TypeDef *TIMx) { TIMx->DIER &= ~TIM_DIER_CC1IE; }
inline void LL_TIM_DisableIT_CC2(TIM_TypeDef *TIMx) { TIMx->DIER &= ~TIM_DIER_CC2IE; }
inline void LL_TIM_DisableIT_CC3(TIM_TypeDef *TIMx) { TIMx->DIER &= ~TIM_DIER_CC3IE; }
inline void LL_TIM_DisableIT_CC4(TIM_TypeDef *TIMx) { TIMx->DIER &= ~TIM_DIER_CC4IE; }
inline void LL_TIM_DisableIT_COM(TIM_TypeDef *TIMx) { TIMx->DIER &= ~TIM_DIER_COMIE; }
inline void LL_TIM_DisableIT_TRIG(TIM_TypeDef *TIMx) { TIMx->DIER &= ~TIM_DIER_TIE; }
inline void LL_TIM_DisableIT_BRK(TIM_TypeDef *TIMx) { TIMx->DIER &= ~TIM_DIER_BIE; }

inline uint32 LL_TIM_IsEnabledIT_UPDATE(const TIM_TypeDef *TIMx) { return (TIMx->DIER & TIM_DIER_UIE) != 0U ? 1U : 0U; }
inline uint32 LL_TIM_IsEnabledIT_CC1(const TIM_TypeDef *TIMx) { return (TIMx->DIER & TIM_DIER_CC1IE) != 0U ? 1U : 0U; }
inline uint32 LL_TIM_IsEnabledIT_CC2(const TIM_TypeDef *TIMx) { return (TIMx->DIER & TIM_DIER_CC2IE) != 0U ? 1U : 0U; }
inline uint32 LL_TIM_IsEnabledIT_CC3(const TIM_TypeDef *TIMx) { return (TIMx->DIER & TIM_DIER_CC3IE) != 0U ? 1U : 0U; }
inline uint32 LL_TIM_IsEnabledIT_CC4(const TIM_TypeDef *TIMx) { return (TIMx->DIER & TIM_DIER_CC4IE) != 0U ? 1U : 0U; }
inline uint32 LL_TIM_IsEnabledIT_COM(const TIM_TypeDef *TIMx) { return (TIMx->DIER & TIM_DIER_COMIE) != 0U ? 1U : 0U; }
inline uint32 LL_TIM_IsEnabledIT_TRIG(const TIM_TypeDef *TIMx) { return (TIMx->DIER & TIM_DIER_TIE) != 0U ? 1U : 0U; }
inline uint32 LL_TIM_IsEnabledIT_BRK(const TIM_TypeDef *TIMx) { return (TIMx->DIER & TIM_DIER_BIE) != 0U ? 1U : 0U; }

inline void LL_TIM_EnableDMAReq_UPDATE(TIM_TypeDef *TIMx) { TIMx->DIER |= TIM_DIER_UDE; }
inline void LL_TIM_EnableDMAReq_CC1(TIM_TypeDef *TIMx) { TIMx->DIER |= TIM_DIER_CC1DE; }
inline void LL_TIM_EnableDMAReq_CC2(TIM_TypeDef *TIMx) { TIMx->DIER |= TIM_DIER_CC2DE; }
inline void LL_TIM_EnableDMAReq_CC3(TIM_TypeDef *TIMx) { TIMx->DIER |= TIM_DIER_CC3DE; }
inline void LL_TIM_EnableDMAReq_CC4(TIM_TypeDef *TIMx) { TIMx->DIER |= TIM_DIER_CC4DE; }
inline void LL_TIM_EnableDMAReq_COM(TIM_TypeDef *TIMx) { TIMx->DIER |= TIM_DIER_COMDE; }
inline void LL_TIM_EnableDMAReq_TRIG(TIM_TypeDef *TIMx) { TIMx->DIER |= TIM_DIER_TDE; }

inline void LL_TIM_DisableDMAReq_UPDATE(TIM_TypeDef *TIMx) { TIMx->DIER &= ~TIM_DIER_UDE; }
inline void LL_TIM_DisableDMAReq_CC1(TIM_TypeDef *TIMx) { TIMx->DIER &= ~TIM_DIER_CC1DE; }
inline void LL_TIM_DisableDMAReq_CC2(TIM_TypeDef *TIMx) { TIMx->DIER &= ~TIM_DIER_CC2DE; }
inline void LL_TIM_DisableDMAReq_CC3(TIM_TypeDef *TIMx) { TIMx->DIER &= ~TIM_DIER_CC3DE; }
inline void LL_TIM_DisableDMAReq_CC4(TIM_TypeDef *TIMx) { TIMx->DIER &= ~TIM_DIER_CC4DE; }
inline void LL_TIM_DisableDMAReq_COM(TIM_TypeDef *TIMx) { TIMx->DIER &= ~TIM_DIER_COMDE; }
inline void LL_TIM_DisableDMAReq_TRIG(TIM_TypeDef *TIMx) { TIMx->DIER &= ~TIM_DIER_TDE; }


// Flags. A flag is cleared by writing 0 to it, so a clear keeps every other flag.
inline uint32 LL_TIM_IsActiveFlag_UPDATE(const TIM_TypeDef *TIMx) { return (TIMx->SR & TIM_SR_UIF) != 0U ? 1U : 0U; }
inline uint32 LL_TIM_IsActiveFlag_CC1(const TIM_TypeDef *TIMx) { return (TIMx->SR & TIM_SR_CC1IF) != 0U ? 1U : 0U; }
inline uint32 LL_TIM_IsActiveFlag_CC2(const TIM_TypeDef *TIMx) { return (TIMx->SR & TIM_SR_CC2IF) != 0U ? 1U : 0U; }
inline uint32 LL_TIM_IsActiveFlag_CC3(const TIM_TypeDef *TIMx) { return (TIMx->SR & TIM_SR_CC3IF) != 0U ? 1U : 0U; }
inline uint32 LL_TIM_IsActiveFlag_CC4(const TIM_TypeDef *TIMx) { return (TIMx->SR & TIM_SR_CC4IF) != 0U ? 1U : 0U; }
inline uint32 LL_TIM_IsActiveFlag_COM(const TIM_TypeDef *TIMx) { return (TIMx->SR & TIM_SR_COMIF) != 0U ? 1U : 0U; }
inline uint32 LL_TIM_IsActiveFlag_TRIG(const TIM_TypeDef *TIMx) { return (TIMx->SR & TIM_SR_TIF) != 0U ? 1U : 0U; }
inline uint32 LL_TIM_IsActiveFlag_BRK(const TIM_TypeDef *TIMx) { return (TIMx->SR & TIM_SR_BIF) != 0U ? 1U : 0U; }

inline void LL_TIM_ClearFlag_UPDATE(TIM_TypeDef *TIMx) { TIMx->SR &= ~TIM_SR_UIF; }
inline void LL_TIM_ClearFlag_CC1(TIM_TypeDef *TIMx) { TIMx->SR &= ~TIM_SR_CC1IF; }
inline void LL_TIM_ClearFlag_CC2(TIM_TypeDef *TIMx) { TIMx->SR &= ~TIM_SR_CC2IF; }
inline void LL_TIM_ClearFlag_CC3(TIM_TypeDef *TIMx) { TIMx->SR &= ~TIM_SR_CC3IF; }
inline void LL_TIM_ClearFlag_CC4(TIM_TypeDef *TIMx) { TIMx->SR &= ~TIM_SR_CC4IF; }
inline void LL_TIM_ClearFlag_COM(TIM_TypeDef *TIMx) { TIMx->SR &= ~TIM_SR_COMIF; }
inline void LL_TIM_ClearFlag_TRIG(TIM_TypeDef *TIMx) { TIMx->SR &= ~TIM_SR_TIF; }
inline void LL_TIM_ClearFlag_BRK(TIM_TypeDef *TIMx) { TIMx->SR &= ~TIM_SR_BIF; }
