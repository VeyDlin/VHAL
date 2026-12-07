#pragma once
// Register model of the G0 ADC for the host tests. It has the LL names that ADCAdapterG0.h reaches. The DMA model is Stm32G0DmaSim.h,
// which this header includes, because ADCAdapterG0.h includes DMAAdapterG0.h. The analog watchdog, the end-of-sampling and overrun
// interrupts, the regular DMA request (CFGR1 DMAEN and DMACFG, RM0444 section 15.12.4), the end-of-conversion interrupt (IER EOCIE,
// section 15.12.2), the conversion commands (CR ADSTART, ADSTP, ADDIS and ADEN, sections 15.12.3 and 15.3.4) and the data register
// are modelled by their RM0444 bits, which the tests read and write. Every other LL name is a no-op or zero, because no test path
// under test reads it. The clock comes from the F4 host shim, which the test build puts on its include path.
#include <System/System.h>
#include <SimTick.h>
#include <cstdint>
#include <vector>
#include "Stm32G0DmaSim.h"


// Register bits (RM0444 sections 15.12.x). The watchdog 1 channel selection is AWD1CH in CFGR1, and the watchdogs 2 and 3 take a
// bit per channel in AWD2CR and AWD3CR.
#define ADC_ISR_EOSMP    (1U << 1)
#define ADC_ISR_EOC      (1U << 2)
#define ADC_ISR_AWD1     (1U << 7)
#define ADC_ISR_AWD2     (1U << 8)
#define ADC_ISR_AWD3     (1U << 9)
#define ADC_IER_EOCIE    (1U << 2)
#define ADC_IER_EOSMPIE  (1U << 1)
#define ADC_IER_OVRIE    (1U << 4)
#define ADC_IER_AWD1IE   (1U << 7)
#define ADC_IER_AWD2IE   (1U << 8)
#define ADC_IER_AWD3IE   (1U << 9)
#define ADC_CFGR1_DMAEN   (1U << 0)
#define ADC_CFGR1_DMACFG  (1U << 1)
#define ADC_CFGR1_AWD1SGL (1U << 22)
#define ADC_CFGR1_AWD1EN  (1U << 23)
#define ADC_CFGR1_AWD1CH  (0x1FU << 26)
#define ADC_CFGR1_AWD1CH_Pos 26U
#define ADC_CFGR1_CONT    (1U << 13)
#define ADC_CFGR1_EXTEN_0    (1U << 10)
#define ADC_CFGR1_EXTEN_Msk  (3U << 10)
#define ADC_CFGR1_EXTSEL_0   (1U << 6)    // RM0444 section 15.12.4: EXTSEL[2:0] at bits 8:6.
#define ADC_CFGR1_EXTSEL_1   (1U << 7)
#define ADC_CFGR1_EXTSEL_2   (1U << 8)
#define ADC_CFGR1_EXTSEL_Msk (7U << 6)
#define ADC_CFGR1_OVRMOD     (1U << 12)
#define ADC_CFGR1_DISCEN     (1U << 16)
#define ADC_CFGR1_WAIT       (1U << 14)
#define ADC_CFGR1_AUTOFF     (1U << 15)
#define ADC_CFGR1_ALIGN      (1U << 5)
#define ADC_CFGR1_RES_Msk    (3U << 3)    // RM0444 section 15.12.4: RES[1:0] at bits 4:3.
#define ADC_CFGR1_RES_0      (1U << 3)
#define ADC_CFGR1_RES_1      (1U << 4)
#define ADC_CFGR1_CHSELRMOD  (1U << 21)
// The sequence of CHSELR in the alternate mode (RM0444 section 15.12.10): SQn is a 4-bit field at 4(n-1), and 0xF ends the sequence.
#define ADC_CHSELR_SQ1       (0xFU << 0)
#define ADC_CHSELR_SQ2       (0xFU << 4)
#define ADC_CHSELR_SQ3       (0xFU << 8)
#define ADC_CHSELR_SQ4       (0xFU << 12)
#define ADC_CHSELR_SQ5       (0xFU << 16)
#define ADC_CHSELR_SQ6       (0xFU << 20)
#define ADC_CHSELR_SQ7       (0xFU << 24)
#define ADC_CHSELR_SQ8       (0xFU << 28)
#define ADC_CCR_PRESC_Msk    (0xFU << 18)  // The common clock of the G0 is the prescaler (RM0444 section 15.12.16).
#define LL_ADC_REG_TRIG_EXT_RISING (ADC_CFGR1_EXTEN_0)
#define ADC_CR_ADEN          (1U << 0)
#define ADC_CR_ADDIS         (1U << 1)
#define ADC_CR_ADSTART       (1U << 2)
#define ADC_CR_ADSTP         (1U << 4)


// CFGR1 (RM0444 section 15.12.4): the software may program it only while ADEN is cleared, and the hardware ignores a write made while
// ADEN is set. The register reads its enable from the CR of the same ADC_TypeDef, so a write through any path is dropped while the
// ADC is enabled. Only the value is copied on a copy, and the owner links the enable again.
struct EnableGuardedRegister {
	uint32 value = 0;
	const uint32 *control = nullptr;

	EnableGuardedRegister() = default;

	EnableGuardedRegister(const EnableGuardedRegister &other): value(other.value) { }

	EnableGuardedRegister &operator=(const EnableGuardedRegister &other) {
		value = other.value;
		return *this;
	}

	EnableGuardedRegister &operator=(uint32 newValue) {
		if (control == nullptr || (*control & ADC_CR_ADEN) == 0U) {
			value = newValue;
		}
		return *this;
	}

	EnableGuardedRegister &operator&=(uint32 mask) {
		return *this = (value & mask);
	}

	EnableGuardedRegister &operator|=(uint32 bits) {
		return *this = (value | bits);
	}

	operator uint32() const {
		return value;
	}
};


// A register whose bits in guardedBits are written only while ADSTART is cleared (RM0444 section 15.12.2, the watchdog enables of IER).
// A write to one of those bits is dropped while a regular group runs, as the hardware drops it. Other bits are written as usual.
template<uint32 guardedBits>
struct RunningGuardedRegister {
	uint32 value = 0;
	const uint32 *control = nullptr;

	RunningGuardedRegister() = default;

	RunningGuardedRegister(const RunningGuardedRegister &other): value(other.value) { }

	RunningGuardedRegister &operator=(const RunningGuardedRegister &other) {
		value = other.value;
		return *this;
	}

	RunningGuardedRegister &operator=(uint32 newValue) {
		uint32 blocked = 0U;
		if (control != nullptr && (*control & ADC_CR_ADSTART) != 0U) {
			blocked = guardedBits;
		}
		value = (newValue & ~blocked) | (value & blocked);
		return *this;
	}

	RunningGuardedRegister &operator&=(uint32 mask) {
		return *this = (value & mask);
	}

	RunningGuardedRegister &operator|=(uint32 bits) {
		return *this = (value | bits);
	}

	operator uint32() const {
		return value;
	}
};


// The register fields the adapter touches. The names follow the CMSIS G0 ADC structure.
struct ADC_TypeDef {
	uint32 ISR = 0;
	RunningGuardedRegister<ADC_IER_AWD1IE | ADC_IER_AWD2IE | ADC_IER_AWD3IE> IER;
	uint32 CR = 0;
	EnableGuardedRegister CFGR1;
	uint32 CFGR2 = 0;
	// CHSELR is written only while ADSTART is cleared (RM0444 section 15.12.10), and SMPR likewise (section 15.12.6).
	RunningGuardedRegister<0xFFFFFFFFU> CHSELR;
	RunningGuardedRegister<0xFFFFFFFFU> SMPR;
	uint32 AWD1TR = 0;
	uint32 AWD2TR = 0;
	uint32 AWD3TR = 0;
	EnableGuardedRegister AWD2CR;
	EnableGuardedRegister AWD3CR;
	uint32 DR = 0;

	ADC_TypeDef() {
		Link();
	}

	ADC_TypeDef(const ADC_TypeDef &other) {
		Assign(other);
		Link();
	}

	ADC_TypeDef &operator=(const ADC_TypeDef &other) {
		Assign(other);
		return *this;
	}

private:
	void Link() {
		IER.control = &CR;
		CHSELR.control = &CR;
		SMPR.control = &CR;
		CFGR1.control = &CR;
		AWD2CR.control = &CR;
		AWD3CR.control = &CR;
	}

	void Assign(const ADC_TypeDef &other) {
		ISR = other.ISR;
		IER = other.IER;
		CR = other.CR;
		CFGR1 = other.CFGR1;
		CFGR2 = other.CFGR2;
		CHSELR = other.CHSELR;
		SMPR = other.SMPR;
		AWD1TR = other.AWD1TR;
		AWD2TR = other.AWD2TR;
		AWD3TR = other.AWD3TR;
		AWD2CR = other.AWD2CR;
		AWD3CR = other.AWD3CR;
		DR = other.DR;
	}
};


struct ADC_Common_TypeDef {
	uint32 CCR = 0;
};


// The ADC of the device. The G0 has one ADC, and the DMA path refuses any other pointer.
inline ADC_TypeDef simAdc1;
#define ADC1 (&simAdc1)
// The common registers (CCR) of the one ADC of the G0.
inline ADC_Common_TypeDef simAdcCommon;
#define __LL_ADC_COMMON_INSTANCE(adc)  (&simAdcCommon)


// Whether a stop (ADSTP) and a disable (ADDIS) complete, as the hardware completes them. A test sets one to false to see the wait for
// its end run out the timeout.
inline bool simStopCompletes = true;
inline bool simDisableCompletes = true;

// Each stop, start and disable command is counted, so a test sees how many stop windows a call opened (RM0444 section 15.3.14).
inline uint32 simRegularStops = 0;
inline uint32 simRegularStarts = 0;
inline uint32 simDisables = 0;


struct LL_ADC_InitTypeDef {
	uint32 Clock = 0;
	uint32 Resolution = 0;
	uint32 DataAlignment = 0;
	uint32 LowPowerMode = 0;
};


struct LL_ADC_CommonInitTypeDef {
	uint32 CommonClock = 0;
};


struct LL_ADC_REG_InitTypeDef {
	uint32 TriggerSource = 0;
	uint32 SequencerLength = 0;
	uint32 SequencerDiscont = 0;
	uint32 ContinuousMode = 0;
	uint32 DMATransfer = 0;
	uint32 Overrun = 0;
};


// LL constants. The channel constants are the channel numbers; the others are zero, since no test path reads them. The regular DMA
// request modes are the CFGR1 bits (RM0444 section 15.12.4): one shot is DMAEN alone, circular is DMAEN with DMACFG. The continuous
// mode is CONT, and the single mode is CONT cleared.
#define LL_ADC_CHANNEL_0                               0U
#define LL_ADC_CHANNEL_1                               1U
#define LL_ADC_CHANNEL_2                               2U
#define LL_ADC_CHANNEL_3                               3U
#define LL_ADC_CHANNEL_4                               4U
#define LL_ADC_CHANNEL_5                               5U
#define LL_ADC_CHANNEL_6                               6U
#define LL_ADC_CHANNEL_7                               7U
#define LL_ADC_CHANNEL_8                               8U
#define LL_ADC_CHANNEL_9                               9U
#define LL_ADC_CHANNEL_10                              10U
#define LL_ADC_CHANNEL_11                              11U
#define LL_ADC_CHANNEL_12                              12U
#define LL_ADC_CHANNEL_13                              13U
#define LL_ADC_CHANNEL_14                              14U
#define LL_ADC_CHANNEL_15                              15U
#define LL_ADC_CHANNEL_16                              16U
#define LL_ADC_CHANNEL_17                              17U
#define LL_ADC_CHANNEL_18                              18U
#define LL_ADC_CLOCK_FREQ_MODE_HIGH                    0U
#define LL_ADC_CLOCK_SYNC_PCLK_DIV2                    0U
#define LL_ADC_CLOCK_SYNC_PCLK_DIV4                    0U
#define LL_ADC_DATA_ALIGN_LEFT                         0U
#define LL_ADC_DATA_ALIGN_RIGHT                        0U
#define LL_ADC_DELAY_INTERNAL_REGUL_STAB_US            0U
#define LL_ADC_DMA_REG_REGULAR_DATA                    0U
#define LL_ADC_LP_MODE_NONE                            0U
#define LL_ADC_OVS_DISABLE                             0U
#define LL_ADC_REG_CONV_CONTINUOUS                     ADC_CFGR1_CONT
#define LL_ADC_REG_CONV_SINGLE                         0U
#define LL_ADC_REG_DMA_TRANSFER_NONE                   0U
#define LL_ADC_REG_DMA_TRANSFER_LIMITED                ADC_CFGR1_DMAEN
#define LL_ADC_REG_DMA_TRANSFER_UNLIMITED              (ADC_CFGR1_DMACFG | ADC_CFGR1_DMAEN)
#define LL_ADC_REG_OVR_DATA_PRESERVED                  0U
#define LL_ADC_REG_RANK_1                              0U
#define LL_ADC_REG_RANK_2                              0U
#define LL_ADC_REG_RANK_3                              0U
#define LL_ADC_REG_RANK_4                              0U
#define LL_ADC_REG_RANK_5                              0U
#define LL_ADC_REG_RANK_6                              0U
#define LL_ADC_REG_RANK_7                              0U
#define LL_ADC_REG_RANK_8                              0U
#define LL_ADC_REG_SEQ_CONFIGURABLE                    0U
#define LL_ADC_REG_SEQ_DISCONT_DISABLE                 0U
// The sequence length is the end marker of the CHSELR sequence: the field after the last rank is set to 0xF (RM0444 section 15.12.10).
#define LL_ADC_REG_SEQ_SCAN_DISABLE                    ADC_CHSELR_SQ2
#define LL_ADC_REG_SEQ_SCAN_ENABLE_2RANKS              ADC_CHSELR_SQ3
#define LL_ADC_REG_SEQ_SCAN_ENABLE_3RANKS              ADC_CHSELR_SQ4
#define LL_ADC_REG_SEQ_SCAN_ENABLE_4RANKS              ADC_CHSELR_SQ5
#define LL_ADC_REG_SEQ_SCAN_ENABLE_5RANKS              ADC_CHSELR_SQ6
#define LL_ADC_REG_SEQ_SCAN_ENABLE_6RANKS              ADC_CHSELR_SQ7
#define LL_ADC_REG_SEQ_SCAN_ENABLE_7RANKS              ADC_CHSELR_SQ8
#define LL_ADC_REG_SEQ_SCAN_ENABLE_8RANKS              0U
#define LL_ADC_REG_TRIG_EXT_EXTI_LINE11                (ADC_CFGR1_EXTSEL_2 | ADC_CFGR1_EXTSEL_1 | ADC_CFGR1_EXTSEL_0 | ADC_CFGR1_EXTEN_0)
#define LL_ADC_REG_TRIG_EXT_TIM15_TRGO                 (ADC_CFGR1_EXTSEL_2 | ADC_CFGR1_EXTEN_0)
#define LL_ADC_REG_TRIG_EXT_TIM1_CH4                   (ADC_CFGR1_EXTSEL_0 | ADC_CFGR1_EXTEN_0)
#define LL_ADC_REG_TRIG_EXT_TIM1_TRGO2                 (ADC_CFGR1_EXTEN_0)
#define LL_ADC_REG_TRIG_EXT_TIM2_TRGO                  (ADC_CFGR1_EXTSEL_1 | ADC_CFGR1_EXTEN_0)
#define LL_ADC_REG_TRIG_EXT_TIM3_TRGO                  (ADC_CFGR1_EXTSEL_1 | ADC_CFGR1_EXTSEL_0 | ADC_CFGR1_EXTEN_0)
#define LL_ADC_REG_TRIG_EXT_TIM4_TRGO                  (ADC_CFGR1_EXTSEL_2 | ADC_CFGR1_EXTSEL_1 | ADC_CFGR1_EXTEN_0)
#define LL_ADC_REG_TRIG_EXT_TIM6_TRGO                  (ADC_CFGR1_EXTSEL_2 | ADC_CFGR1_EXTSEL_0 | ADC_CFGR1_EXTEN_0)
#define LL_ADC_REG_TRIG_SOFTWARE                       0U
#define LL_ADC_RESOLUTION_10B                          ADC_CFGR1_RES_0
#define LL_ADC_RESOLUTION_12B                          0U
#define LL_ADC_RESOLUTION_6B                           (ADC_CFGR1_RES_1 | ADC_CFGR1_RES_0)
#define LL_ADC_RESOLUTION_8B                           ADC_CFGR1_RES_1
#define LL_ADC_SAMPLINGTIME_160CYCLES_5                0U
#define LL_ADC_SAMPLINGTIME_19CYCLES_5                 0U
#define LL_ADC_SAMPLINGTIME_1CYCLE_5                   0U
#define LL_ADC_SAMPLINGTIME_39CYCLES_5                 0U
#define LL_ADC_SAMPLINGTIME_3CYCLES_5                  0U
#define LL_ADC_SAMPLINGTIME_79CYCLES_5                 0U
#define LL_ADC_SAMPLINGTIME_7CYCLES_5                  0U
#define LL_ADC_SAMPLINGTIME_COMMON_1                   0U
#define LL_ADC_SAMPLINGTIME_COMMON_2                   0U


// LL functions. The analog watchdog and end-of-sampling functions below act on the registers; the others do nothing.
// LL_ADC_Init refuses while the ADC is enabled, and writes RES, ALIGN, WAIT and AUTOFF in CFGR1 (RM0444 section 15.12.4).
inline ErrorStatus LL_ADC_Init(ADC_TypeDef *adc, LL_ADC_InitTypeDef *init) {
	if ((adc->CR & ADC_CR_ADEN) != 0U) {
		return ERROR;
	}

	adc->CFGR1 = (adc->CFGR1 & ~(ADC_CFGR1_RES_Msk | ADC_CFGR1_ALIGN | ADC_CFGR1_WAIT | ADC_CFGR1_AUTOFF)) | init->Resolution | init->DataAlignment | init->LowPowerMode;
	return SUCCESS;
}

// Each reset LL_ADC_DeInit ran, in call order. The reset clears the instance registers, as the vendor does for the instance alone.
inline std::vector<const ADC_TypeDef *> simAdcDeInitCalls;
inline ErrorStatus LL_ADC_DeInit(ADC_TypeDef *adc) {
	simAdcDeInitCalls.push_back(adc);
	*adc = ADC_TypeDef();
	return SUCCESS;
}
// LL_ADC_CommonInit refuses while the ADC of the common group is enabled (the G0 has one ADC), and writes the common clock.
inline ErrorStatus LL_ADC_CommonInit(ADC_Common_TypeDef *common, LL_ADC_CommonInitTypeDef *init) {
	if ((simAdc1.CR & ADC_CR_ADEN) != 0U) {
		return ERROR;
	}

	common->CCR = (common->CCR & ~ADC_CCR_PRESC_Msk) | init->CommonClock;
	return SUCCESS;
}

// The regular-group setters of CFGR1 and CHSELR (RM0444 sections 15.12.4 and 15.12.10). CFGR1 is dropped while ADEN is set, as the hardware
// drops it, so the caller disables the ADC first.
inline void LL_ADC_REG_SetTriggerSource(ADC_TypeDef *adc, uint32 source) {
	adc->CFGR1 = (adc->CFGR1 & ~(ADC_CFGR1_EXTEN_Msk | ADC_CFGR1_EXTSEL_Msk)) | source;
}

inline void LL_ADC_REG_SetSequencerLength(ADC_TypeDef *adc, uint32 length) {
	adc->CHSELR |= length;
}

inline void LL_ADC_REG_SetSequencerDiscont(ADC_TypeDef *adc, uint32 discont) {
	adc->CFGR1 = (adc->CFGR1 & ~ADC_CFGR1_DISCEN) | discont;
}

inline void LL_ADC_REG_SetContinuousMode(ADC_TypeDef *adc, uint32 mode) {
	adc->CFGR1 = (adc->CFGR1 & ~ADC_CFGR1_CONT) | mode;
}

inline void LL_ADC_REG_SetOverrun(ADC_TypeDef *adc, uint32 overrun) {
	adc->CFGR1 = (adc->CFGR1 & ~ADC_CFGR1_OVRMOD) | overrun;
}

// LL_ADC_REG_Init refuses while the ADC is enabled (RM0444 section 15.12.4). Otherwise it writes the trigger source, the discontinuous
// mode, the continuous mode, the DMA request and the overrun behaviour in CFGR1, and the sequence length in CHSELR. The trigger edge is then
// set by LL_ADC_REG_SetTriggerEdge, which the port calls after this function.
inline ErrorStatus LL_ADC_REG_Init(ADC_TypeDef *adc, LL_ADC_REG_InitTypeDef *init) {
	if ((adc->CR & ADC_CR_ADEN) != 0U) {
		return ERROR;
	}

	LL_ADC_REG_SetTriggerSource(adc, init->TriggerSource);
	LL_ADC_REG_SetSequencerDiscont(adc, init->SequencerDiscont);
	LL_ADC_REG_SetContinuousMode(adc, init->ContinuousMode);
	LL_ADC_REG_SetOverrun(adc, init->Overrun);
	adc->CFGR1 = (adc->CFGR1 & ~(ADC_CFGR1_DMAEN | ADC_CFGR1_DMACFG)) | init->DMATransfer;
	LL_ADC_REG_SetSequencerLength(adc, init->SequencerLength);
	return SUCCESS;
}
inline uint32 LL_ADC_IsEnabled(ADC_TypeDef *adc) {
	SimStepTick();
	return (adc->CR & ADC_CR_ADEN) != 0 ? 1U : 0U;
}
inline void LL_ADC_Enable(ADC_TypeDef *adc) { adc->CR |= ADC_CR_ADEN; }

// ADDIS is ignored while a conversion runs (RM0444 section 15.3.4, step 1). It clears ADEN and itself once the disable completes.
inline void LL_ADC_Disable(ADC_TypeDef *adc) {
	simDisables++;
	if ((adc->CR & ADC_CR_ADSTART) != 0U) {
		return;
	}
	adc->CR |= ADC_CR_ADDIS;
	if (simDisableCompletes) {
		adc->CR &= ~(ADC_CR_ADEN | ADC_CR_ADDIS);
	}
}

// ADSTP stops a running group and the hardware clears ADSTART and ADSTP once it is done (RM0444 section 15.3.14). The command is effective
// only while ADSTART is set (RM0444 section 15.12.4). simStopPollsToFinish is how many polls of ADSTART or ADSTP still see the stop running:
// 0 finishes it at the command, and a test sets a number to have the stop complete later, while the software polls it.
inline uint32 simStopPollsToFinish = 0;
inline uint32 simStopPollsLeft = 0;
inline uint32 simRegularStatusPolls = 0;

inline void SimFinishRegularStop(ADC_TypeDef *adc) {
	adc->CR &= ~(ADC_CR_ADSTART | ADC_CR_ADSTP);
}

inline void LL_ADC_REG_StopConversion(ADC_TypeDef *adc) {
	simRegularStops++;
	if ((adc->CR & ADC_CR_ADSTART) == 0U) {
		return;
	}
	adc->CR |= ADC_CR_ADSTP;
	simStopPollsLeft = simStopPollsToFinish;
	if (simStopCompletes && simStopPollsLeft == 0U) {
		SimFinishRegularStop(adc);
	}
}

// A poll of the regular status advances a pending stop: the first simStopPollsToFinish polls see it running, and the next one finds it done.
inline void SimPollRegularStatus(ADC_TypeDef *adc) {
	SimStepTick();
	simRegularStatusPolls++;
	if ((adc->CR & ADC_CR_ADSTP) == 0U || !simStopCompletes) {
		return;
	}
	if (simStopPollsLeft > 0U) {
		simStopPollsLeft--;
		return;
	}
	SimFinishRegularStop(adc);
}
inline uint32 LL_ADC_REG_IsConversionOngoing(ADC_TypeDef *adc) {
	SimPollRegularStatus(adc);
	return (adc->CR & ADC_CR_ADSTART) != 0U ? 1U : 0U;
}
inline uint32 LL_ADC_REG_IsStopConversionOngoing(ADC_TypeDef *adc) {
	SimPollRegularStatus(adc);
	return (adc->CR & ADC_CR_ADSTP) != 0U ? 1U : 0U;
}

// A hardware trigger edge (RM0444 section 15.3.12). It starts a conversion only while ADSTART is set and no stop is pending, and returns
// whether it did, so a test sees that a trigger after an abort converts nothing.
inline bool SimHardwareTriggerEvent(ADC_TypeDef *adc) {
	if ((adc->CR & (ADC_CR_ADSTART | ADC_CR_ADSTP)) != ADC_CR_ADSTART || (adc->CFGR1 & ADC_CFGR1_EXTEN_Msk) == 0U) {
		return false;
	}
	adc->ISR |= ADC_ISR_EOC;
	return true;
}

// The DMA request bits as they stood when the last regular conversion started. A test reads it to see the request of a read.
inline uint32 simDmaModeAtStart = 0;
// A test turns this off to keep a started conversion from ending on its own, so a hardware trigger that never comes is modelled.
inline bool simConversionCompletes = true;
inline void LL_ADC_REG_StartConversion(ADC_TypeDef *adc) {
	simRegularStarts++;
	adc->CR |= ADC_CR_ADSTART;
	simDmaModeAtStart = adc->CFGR1 & (ADC_CFGR1_DMAEN | ADC_CFGR1_DMACFG);
	if (simConversionCompletes) {
		adc->ISR |= ADC_ISR_EOC;
	}
}
inline uint32 LL_ADC_REG_IsTriggerSourceSWStart(ADC_TypeDef *adc) { return (adc->CFGR1 & ADC_CFGR1_EXTEN_Msk) == LL_ADC_REG_TRIG_SOFTWARE; }
inline void LL_ADC_REG_SetTriggerEdge(ADC_TypeDef *adc, uint32 edge) { adc->CFGR1 = (adc->CFGR1 & ~ADC_CFGR1_EXTEN_Msk) | edge; }

// Reading the data ends a single group with a software trigger: the hardware clears ADSTART at the end of the sequence in single mode with
// EXTEN = 00 (RM0444 section 15.3.12). The model ends the group at its first data read, which is right for the one-channel groups the tests
// use. With a hardware trigger ADSTART stays set, so the group runs on until ADSTP.
inline uint16 LL_ADC_REG_ReadConversionData12(ADC_TypeDef *adc) {
	if ((adc->CFGR1 & ADC_CFGR1_CONT) == 0U && (adc->CFGR1 & ADC_CFGR1_EXTEN_Msk) == 0U) {
		adc->CR &= ~ADC_CR_ADSTART;
	}
	return static_cast<uint16>(adc->DR);
}
inline uint32 LL_ADC_IsActiveFlag_EOC(ADC_TypeDef *adc) {
	SimStepTick();
	return (adc->ISR & ADC_ISR_EOC) != 0;
}
inline uint32 LL_ADC_IsEnabledIT_EOC(ADC_TypeDef *adc) { return (adc->IER & ADC_IER_EOCIE) != 0; }
inline void LL_ADC_EnableIT_EOC(ADC_TypeDef *adc) { adc->IER |= ADC_IER_EOCIE; }
inline void LL_ADC_DisableIT_EOC(ADC_TypeDef *adc) { adc->IER &= ~ADC_IER_EOCIE; }
inline void LL_ADC_ClearFlag_EOC(ADC_TypeDef *adc) { adc->ISR &= ~ADC_ISR_EOC; }

// The regular DMA request, written to DMAEN and DMACFG (RM0444 section 15.12.4). NONE clears both.
inline void LL_ADC_REG_SetDMATransfer(ADC_TypeDef *adc, uint32 transfer) {
	adc->CFGR1 = (adc->CFGR1 & ~(ADC_CFGR1_DMAEN | ADC_CFGR1_DMACFG)) | transfer;
}
inline uint32 LL_ADC_REG_GetDMATransfer(ADC_TypeDef *adc) { return adc->CFGR1 & (ADC_CFGR1_DMAEN | ADC_CFGR1_DMACFG); }

// The address the DMA reads the regular data from: the ADC data register (ADC_DR).
inline uint32 LL_ADC_DMA_GetRegAddr(ADC_TypeDef *adc, uint32) {
	return static_cast<uint32>(reinterpret_cast<std::uintptr_t>(&adc->DR));
}

// The watchdogs. The thresholds of watchdog 1 are AWD1TR, of watchdogs 2 and 3 AWD2TR and AWD3TR (12 bits each, HT in bits
// 27:16 and LT in bits 11:0).
inline uint32 LL_ADC_IsActiveFlag_AWD1(ADC_TypeDef *adc) { return (adc->ISR & ADC_ISR_AWD1) != 0; }
inline uint32 LL_ADC_IsActiveFlag_AWD2(ADC_TypeDef *adc) { return (adc->ISR & ADC_ISR_AWD2) != 0; }
inline uint32 LL_ADC_IsActiveFlag_AWD3(ADC_TypeDef *adc) { return (adc->ISR & ADC_ISR_AWD3) != 0; }
inline uint32 LL_ADC_IsEnabledIT_AWD1(ADC_TypeDef *adc) { return (adc->IER & ADC_IER_AWD1IE) != 0; }
inline uint32 LL_ADC_IsEnabledIT_AWD2(ADC_TypeDef *adc) { return (adc->IER & ADC_IER_AWD2IE) != 0; }
inline uint32 LL_ADC_IsEnabledIT_AWD3(ADC_TypeDef *adc) { return (adc->IER & ADC_IER_AWD3IE) != 0; }
inline void LL_ADC_ClearFlag_AWD1(ADC_TypeDef *adc) { adc->ISR &= ~ADC_ISR_AWD1; }
inline void LL_ADC_ClearFlag_AWD2(ADC_TypeDef *adc) { adc->ISR &= ~ADC_ISR_AWD2; }
inline void LL_ADC_ClearFlag_AWD3(ADC_TypeDef *adc) { adc->ISR &= ~ADC_ISR_AWD3; }
inline void LL_ADC_EnableIT_AWD1(ADC_TypeDef *adc) { adc->IER |= ADC_IER_AWD1IE; }
inline void LL_ADC_EnableIT_AWD2(ADC_TypeDef *adc) { adc->IER |= ADC_IER_AWD2IE; }
inline void LL_ADC_EnableIT_AWD3(ADC_TypeDef *adc) { adc->IER |= ADC_IER_AWD3IE; }
inline void LL_ADC_DisableIT_AWD1(ADC_TypeDef *adc) { adc->IER &= ~ADC_IER_AWD1IE; }
inline void LL_ADC_DisableIT_AWD2(ADC_TypeDef *adc) { adc->IER &= ~ADC_IER_AWD2IE; }
inline void LL_ADC_DisableIT_AWD3(ADC_TypeDef *adc) { adc->IER &= ~ADC_IER_AWD3IE; }

inline uint32 LL_ADC_IsEnabledIT_OVR(ADC_TypeDef *adc) { return (adc->IER & ADC_IER_OVRIE) != 0; }
inline void LL_ADC_EnableIT_OVR(ADC_TypeDef *adc) { adc->IER |= ADC_IER_OVRIE; }
inline void LL_ADC_DisableIT_OVR(ADC_TypeDef *adc) { adc->IER &= ~ADC_IER_OVRIE; }

// The end-of-sampling flag and interrupt (RM0444 IER and ISR bit 1).
inline uint32 LL_ADC_IsActiveFlag_EOSMP(ADC_TypeDef *adc) { return (adc->ISR & ADC_ISR_EOSMP) != 0; }
inline uint32 LL_ADC_IsEnabledIT_EOSMP(ADC_TypeDef *adc) { return (adc->IER & ADC_IER_EOSMPIE) != 0; }
inline void LL_ADC_ClearFlag_EOSMP(ADC_TypeDef *adc) { adc->ISR &= ~ADC_ISR_EOSMP; }
inline void LL_ADC_EnableIT_EOSMP(ADC_TypeDef *adc) { adc->IER |= ADC_IER_EOSMPIE; }
inline void LL_ADC_DisableIT_EOSMP(ADC_TypeDef *adc) { adc->IER &= ~ADC_IER_EOSMPIE; }

// Functions that do nothing on the host.
template <typename... Args>
inline void LL_ADC_ClearFlag_ADRDY(Args&&...) { }
template <typename... Args>
inline void LL_ADC_ClearFlag_CCRDY(Args&&...) { }
template <typename... Args>
inline void LL_ADC_ClearFlag_EOS(Args&&...) { }
template <typename... Args>
inline void LL_ADC_ClearFlag_OVR(Args&&...) { }
template <typename... Args>
inline void LL_ADC_DisableIT_EOS(Args&&...) { }
template <typename... Args>
inline void LL_ADC_EnableIT_EOS(Args&&...) { }

template <typename... Args>
inline void LL_ADC_EnableInternalRegulator(Args&&...) { }
template <typename... Args>
inline void LL_ADC_REG_SetSequencerConfigurable(Args&&...) { }
template <typename... Args>
inline void LL_ADC_REG_SetSequencerRanks(Args&&...) { }
template <typename... Args>
inline void LL_ADC_SetCalibrationFactor(Args&&...) { }
template <typename... Args>
inline void LL_ADC_SetChannelSamplingTime(Args&&...) { }
template <typename... Args>
inline void LL_ADC_SetLowPowerMode(Args&&...) { }
template <typename... Args>
inline void LL_ADC_SetOverSamplingScope(Args&&...) { }
// The sampling time code is the SMP field of SMPR, bits 2:0 (RM0444 section 15.12.6). The write is dropped while ADSTART is set.
inline void LL_ADC_SetSamplingTimeCommonChannels(ADC_TypeDef *adc, uint32, uint32 samplingTime) {
	adc->SMPR = samplingTime & 0x7U;
}
template <typename... Args>
inline void LL_ADC_SetTriggerFrequencyMode(Args&&...) { }
template <typename... Args>
inline void LL_ADC_StartCalibration(Args&&...) { }

// Calls the headers make that no test path reads (the results default to zero).
template <typename... Args>
inline uint32 LL_ADC_GetCalibrationFactor(Args&&...) { return 0U; }
template <typename... Args>
inline uint32 LL_ADC_GetLowPowerMode(Args&&...) { return 0U; }
template <typename... Args>
inline uint32 LL_ADC_IsActiveFlag_CCRDY(Args&&...) { return 1U; }
template <typename... Args>
inline uint32 LL_ADC_IsActiveFlag_EOS(Args&&...) { return 0U; }
template <typename... Args>
inline uint32 LL_ADC_IsActiveFlag_OVR(Args&&...) { return 0U; }
template <typename... Args>
inline uint32 LL_ADC_IsCalibrationOnGoing(Args&&...) { return 0U; }
template <typename... Args>
inline uint32 LL_ADC_IsDisableOngoing(Args&&...) { return 0U; }
template <typename... Args>
inline uint32 LL_ADC_IsEnabledIT_CCRDY(Args&&...) { return 0U; }
template <typename... Args>
inline uint32 LL_ADC_IsEnabledIT_EOS(Args&&...) { return 0U; }
