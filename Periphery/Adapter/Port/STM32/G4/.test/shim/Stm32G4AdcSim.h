#pragma once
// Register model of the G4 ADC for the host tests. It has the LL functions and constants that ADCAdapterG4.h reaches, and
// nothing else. The register fields the tests read or write hold the RM0440 bit positions: the injected sequence (JSQR), the
// injected data (JDR1 to JDR4), the trigger fields, the interrupt enables, the flags and the watchdog thresholds. Every other
// constant is zero, because no path under test reads it. The clock comes from the shared F4 host shim, which the test
// build puts on its include path.
#include <System/System.h>
#include <SimTick.h>
#include <cstdint>
#include <vector>


// The DMA model declares the same type under the same guard, so the first of the two that is included declares it.
#ifndef VHAL_G4_SIM_ERROR_STATUS
#define VHAL_G4_SIM_ERROR_STATUS
typedef enum {
	SUCCESS = 0,
	ERROR = 1
} ErrorStatus;
#endif


struct ADC_Common_TypeDef {
	uint32 CCR = 0;
};


// The common registers (CCR) of the one common group the model keeps for ADC1 to ADC5.
inline ADC_Common_TypeDef simAdcCommon;
#define __LL_ADC_COMMON_INSTANCE(adc)  (&simAdcCommon)

// Register bits the model reads or writes (RM0440 sections 21.7.1 to 21.7.18).
#define ADC_ISR_ADRDY    (1U << 0)
#define ADC_ISR_EOSMP    (1U << 1)
#define ADC_ISR_EOC      (1U << 2)
#define ADC_ISR_EOS      (1U << 3)
#define ADC_ISR_OVR      (1U << 4)
#define ADC_ISR_JEOC     (1U << 5)
#define ADC_ISR_JEOS     (1U << 6)
#define ADC_ISR_AWD1     (1U << 7)
#define ADC_ISR_AWD2     (1U << 8)
#define ADC_ISR_AWD3     (1U << 9)
#define ADC_IER_EOSMPIE  (1U << 1)
#define ADC_IER_EOCIE    (1U << 2)
#define ADC_IER_OVRIE    (1U << 4)
#define ADC_IER_JEOCIE   (1U << 5)
#define ADC_IER_JEOSIE   (1U << 6)
#define ADC_IER_AWD1IE   (1U << 7)
#define ADC_IER_AWD2IE   (1U << 8)
#define ADC_IER_AWD3IE   (1U << 9)
#define ADC_CR_ADEN      (1U << 0)
#define ADC_CR_ADSTART   (1U << 2)
#define ADC_CR_ADSTP     (1U << 4)   // RM0440 section 21.7.3: stop of the regular conversion.
#define ADC_CFGR_EXTEN_0   (1U << 10)
#define ADC_CFGR_EXTEN_Msk (3U << 10)
#define ADC_CFGR_CONT      (1U << 13)   // RM0440 section 21.7.4: single (0) or continuous (1) regular conversions.
#define ADC_CFGR_EXTEN_1   (1U << 11)
#define ADC_CFGR_EXTSEL_0  (1U << 5)    // RM0440 section 21.7.4: EXTSEL[4:0] at bits 9:5.
#define ADC_CFGR_EXTSEL_1  (1U << 6)
#define ADC_CFGR_EXTSEL_2  (1U << 7)
#define ADC_CFGR_EXTSEL_3  (1U << 8)
#define ADC_CFGR_EXTSEL_4  (1U << 9)
#define ADC_CFGR_EXTSEL_Msk (0x1FU << 5)
#define ADC_CFGR_OVRMOD    (1U << 12)
#define ADC_CFGR_DISCEN    (1U << 16)
#define ADC_CFGR_DISCNUM_Msk (7U << 17)
#define ADC_CFGR_ALIGN     (1U << 15)
#define ADC_CFGR_AUTDLY    (1U << 14)
#define ADC_CFGR_RES_0     (1U << 3)    // RM0440 section 21.7.4: RES[1:0] at bits 4:3.
#define ADC_CFGR_RES_1     (1U << 4)
#define ADC_CFGR_RES_Msk   (3U << 3)
#define ADC_SQR1_L_Msk     0x0FU        // RM0440 section 21.7.11: L[3:0] at bits 3:0.
#define ADC_CCR_CKMODE_0   (1U << 16)   // RM0440 section 21.7.x ADC_CCR: CKMODE[1:0] at bits 17:16.
#define ADC_CCR_CKMODE_1   (1U << 17)
#define ADC_CCR_CKMODE_Msk (3U << 16)
// The regular DMA request: DMAEN (bit 0) enables it, and DMACFG (bit 1) selects circular mode. RM0440 section 21.7.4.
#define ADC_CFGR_DMAEN   (1U << 0)
#define ADC_CFGR_DMACFG  (1U << 1)
#define ADC_CR_JADSTART  (1U << 3)
#define ADC_CR_JADSTP    (1U << 5)   // RM0440 section 21.7.3: stop of the injected conversion.
#define ADC_CR_ADVREGEN  (1U << 28)
#define ADC_CR_DEEPPWD   (1U << 29)
#define ADC_CR_ADCALDIF  (1U << 30)
#define ADC_CFGR_AWD1SGL (1U << 22)
#define ADC_CFGR_AWD1EN  (1U << 23)
#define ADC_CFGR_JAWD1EN (1U << 24)
#define ADC_CFGR_AWD1CH_Msk (0x1FU << 26)
#define ADC_CFGR_AWD1CH_Pos 26U
#define ADC_JSQR_JL_Msk (3U << 0)
#define ADC_JSQR_JEXTSEL_Msk (0x1FU << 2)
#define ADC_JSQR_JEXTEN_Msk (3U << 7)
#define ADC_JSQR_JSQ1_Pos 9U


// A register whose bits in regularBits are written only while ADSTART = 0, and whose bits in injectedBits are written only while
// JADSTART = 0 (the field notes of sections 21.7.2, 21.7.4, 21.7.19 and 21.7.20).
// A write to a restricted bit is dropped while the guard it names is set, as the hardware drops it. A bit that needs both is in both
// masks, so it is dropped while either group runs. Only the value is copied on a copy, and the owner links the guard again.
// The guard is found through controlOffset, the distance in bytes to CR of the owner. That distance is the same in every ADC_TypeDef, so two
// copies of the registers hold the same bytes, and a memcmp of them compares the values only.
// enabledBits are written only while ADEN = 0 (RM0440 section 21.4.10), for the DIFSEL bits (section 21.7.21).
template<uint32 regularBits, uint32 injectedBits, uint32 enabledBits = 0>
struct GuardedRegister {
	uint32 value = 0;
	int32 controlOffset = 0;

	GuardedRegister() = default;

	GuardedRegister(const GuardedRegister &other): value(other.value) { }

	GuardedRegister &operator=(const GuardedRegister &other) {
		value = other.value;
		return *this;
	}

	void LinkControl(const uint32 &control) {
		controlOffset = static_cast<int32>(reinterpret_cast<const uint8 *>(&control) - reinterpret_cast<const uint8 *>(this));
	}

	GuardedRegister &operator=(uint32 newValue) {
		uint32 blocked = 0U;
		if (controlOffset != 0) {
			uint32 controlValue = *reinterpret_cast<const uint32 *>(reinterpret_cast<const uint8 *>(this) + controlOffset);
			if ((controlValue & ADC_CR_ADSTART) != 0U) {
				blocked |= regularBits;
			}
			if ((controlValue & ADC_CR_JADSTART) != 0U) {
				blocked |= injectedBits;
			}
			if ((controlValue & ADC_CR_ADEN) != 0U) {
				blocked |= enabledBits;
			}
		}
		value = (newValue & ~blocked) | (value & blocked);
		return *this;
	}

	GuardedRegister &operator&=(uint32 mask) {
		return *this = (value & mask);
	}

	GuardedRegister &operator|=(uint32 bits) {
		return *this = (value | bits);
	}

	operator uint32() const {
		return value;
	}
};


// The restricted bits of each register the watchdog writes. CFGR: AWD1EN needs ADSTART = 0 (RM0440 section 21.7.4); AWD1SGL and
// AWD1CH need ADSTART = 0 and JADSTART = 0; JAWD1EN needs JADSTART = 0. The other CFGR bits are not modelled here.
// IER: AWD1IE to AWD3IE need ADSTART = 0 and JADSTART = 0 (section 21.7.2). The other IER bits are not modelled here.
// AWD2CR and AWD3CR hold the 19 channel bits 18:0, which need both groups stopped (sections 21.7.19 and 21.7.20).
// The thresholds TR1 to TR3 are not guarded: section 21.4.10 allows ADC_TRy to change during a conversion, and the note of section
// 21.4.28 applies the new values from the next conversion. The field notes of sections 21.7.8 to 21.7.10 say ADSTART = 0 instead; the
// model follows 21.4.10 and 21.4.28.
// CFGR (RM0440 section 21.7.4). The regular fields are written only while ADSTART = 0: AWD1EN, DISCNUM, DISCEN, CONT, OVRMOD, EXTEN and
// EXTSEL. The bits that need ADSTART = 0 and JADSTART = 0 are in both masks: AWD1SGL, AWD1CH, ALIGN, RES, DMAEN and DMACFG. JAWD1EN needs
// JADSTART = 0.
#define VHAL_G4_SIM_CFGR_REGULAR_MASK (ADC_CFGR_AWD1EN | ADC_CFGR_DISCNUM_Msk | ADC_CFGR_DISCEN | ADC_CFGR_CONT | ADC_CFGR_OVRMOD | ADC_CFGR_EXTEN_Msk | ADC_CFGR_EXTSEL_Msk | VHAL_G4_SIM_CFGR_BOTH_MASK)
#define VHAL_G4_SIM_CFGR_BOTH_MASK (ADC_CFGR_AWD1SGL | ADC_CFGR_AWD1CH_Msk | ADC_CFGR_ALIGN | ADC_CFGR_RES_Msk | ADC_CFGR_DMAEN | ADC_CFGR_DMACFG)
#define VHAL_G4_SIM_CFGR_INJECTED_MASK (ADC_CFGR_JAWD1EN | VHAL_G4_SIM_CFGR_BOTH_MASK)
// DIFSEL[18:0] (RM0440 section 21.7.21): written only while ADEN = 0.
#define VHAL_G4_SIM_DIFSEL_MASK 0x0007FFFFU
// SMPR1 and SMPR2 (RM0440 sections 21.7.6 and 21.7.7): written only while ADSTART = 0 and JADSTART = 0.
// SQR1 to SQR4 (sections 21.7.11 to 21.7.14): written only while ADSTART = 0.
// JSQR (section 21.7.16): written only while JADSTART = 0.
#define VHAL_G4_SIM_IER_WATCHDOG_MASK (ADC_IER_AWD1IE | ADC_IER_AWD2IE | ADC_IER_AWD3IE)
#define VHAL_G4_SIM_AWDCR_MASK 0x0007FFFFU


struct ADC_TypeDef {
	uint32 ISR = 0;
	GuardedRegister<VHAL_G4_SIM_IER_WATCHDOG_MASK, VHAL_G4_SIM_IER_WATCHDOG_MASK> IER;
	uint32 CR = 0;
	GuardedRegister<VHAL_G4_SIM_CFGR_REGULAR_MASK, VHAL_G4_SIM_CFGR_INJECTED_MASK> CFGR;
	uint32 TR1 = 0;
	uint32 TR2 = 0;
	uint32 TR3 = 0;
	GuardedRegister<VHAL_G4_SIM_AWDCR_MASK, VHAL_G4_SIM_AWDCR_MASK> AWD2CR;
	GuardedRegister<VHAL_G4_SIM_AWDCR_MASK, VHAL_G4_SIM_AWDCR_MASK> AWD3CR;
	GuardedRegister<0xFFFFFFFFU, 0U> SQR1;
	GuardedRegister<0xFFFFFFFFU, 0U> SQR2;
	GuardedRegister<0xFFFFFFFFU, 0U> SQR3;
	GuardedRegister<0xFFFFFFFFU, 0U> SQR4;
	GuardedRegister<0xFFFFFFFFU, 0xFFFFFFFFU> SMPR1;
	GuardedRegister<0xFFFFFFFFU, 0xFFFFFFFFU> SMPR2;
	GuardedRegister<0U, 0xFFFFFFFFU, VHAL_G4_SIM_DIFSEL_MASK> DIFSEL;
	GuardedRegister<0U, 0xFFFFFFFFU> JSQR;
	uint32 DR = 0;
	uint32 JDR[4] = { 0, 0, 0, 0 };

	ADC_TypeDef() {
		Link();
	}

	ADC_TypeDef(const ADC_TypeDef &other):
		ISR(other.ISR), IER(other.IER), CR(other.CR), CFGR(other.CFGR), TR1(other.TR1), TR2(other.TR2), TR3(other.TR3),
		AWD2CR(other.AWD2CR), AWD3CR(other.AWD3CR), SQR1(other.SQR1), SQR2(other.SQR2), SQR3(other.SQR3), SQR4(other.SQR4),
		SMPR1(other.SMPR1), SMPR2(other.SMPR2), DIFSEL(other.DIFSEL), JSQR(other.JSQR), DR(other.DR) {
		for (uint8 i = 0; i < 4; i++) {
			JDR[i] = other.JDR[i];
		}
		Link();
	}

	// A copy of the registers keeps the guards of this instance, which the reset and the test copies rely on.
	ADC_TypeDef &operator=(const ADC_TypeDef &other) {
		ISR = other.ISR;
		IER = other.IER;
		CR = other.CR;
		CFGR = other.CFGR;
		TR1 = other.TR1;
		TR2 = other.TR2;
		TR3 = other.TR3;
		AWD2CR = other.AWD2CR;
		AWD3CR = other.AWD3CR;
		SQR1 = other.SQR1;
		SQR2 = other.SQR2;
		SQR3 = other.SQR3;
		SQR4 = other.SQR4;
		SMPR1 = other.SMPR1;
		SMPR2 = other.SMPR2;
		DIFSEL = other.DIFSEL;
		JSQR = other.JSQR;
		DR = other.DR;
		for (uint8 i = 0; i < 4; i++) {
			JDR[i] = other.JDR[i];
		}
		return *this;
	}

private:
	void Link() {
		IER.LinkControl(CR);
		CFGR.LinkControl(CR);
		AWD2CR.LinkControl(CR);
		AWD3CR.LinkControl(CR);
		SQR1.LinkControl(CR);
		SQR2.LinkControl(CR);
		SQR3.LinkControl(CR);
		SQR4.LinkControl(CR);
		SMPR1.LinkControl(CR);
		SMPR2.LinkControl(CR);
		DIFSEL.LinkControl(CR);
		JSQR.LinkControl(CR);
	}
};


// The five instances of the G4 (RM0440 section 21). Each is a model register block, so an adapter built on ADCn is told apart from
// another instance by its pointer, as on the part.
inline ADC_TypeDef simAdc1;
inline ADC_TypeDef simAdc2;
inline ADC_TypeDef simAdc3;
inline ADC_TypeDef simAdc4;
inline ADC_TypeDef simAdc5;
#define ADC1 (&simAdc1)
#define ADC2 (&simAdc2)
#define ADC3 (&simAdc3)
#define ADC4 (&simAdc4)
#define ADC5 (&simAdc5)


struct LL_ADC_InitTypeDef {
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


// LL constants. The values that a path under test reads are the RM0440 codes; the rest are zero.
#define LL_ADC_CHANNEL_0                         0U
#define LL_ADC_CHANNEL_1                         1U
#define LL_ADC_CHANNEL_2                         2U
#define LL_ADC_CHANNEL_3                         3U
#define LL_ADC_CHANNEL_4                         4U
#define LL_ADC_CHANNEL_5                         5U
#define LL_ADC_CHANNEL_6                         6U
#define LL_ADC_CHANNEL_7                         7U
#define LL_ADC_CHANNEL_8                         8U
#define LL_ADC_CHANNEL_9                         9U
#define LL_ADC_CHANNEL_10                        10U
#define LL_ADC_CHANNEL_11                        11U
#define LL_ADC_CHANNEL_12                        12U
#define LL_ADC_CHANNEL_13                        13U
#define LL_ADC_CHANNEL_14                        14U
#define LL_ADC_CHANNEL_15                        15U
#define LL_ADC_CHANNEL_16                        16U
#define LL_ADC_CHANNEL_17                        17U
#define LL_ADC_CHANNEL_18                        18U
// The regular trigger sources: EXTSEL is the source code (RM0440 section 21.7.4, Table 173) and EXTEN_0 is the rising edge, which the
// vendor ADC_REG_TRIG_EXT_EDGE_DEFAULT sets. The codes are the vendor's, so the model writes the source the port passes.
#define LL_ADC_REG_TRIG_SOFTWARE                 0U
#define LL_ADC_REG_TRIG_EXT_TIM1_TRGO            (ADC_CFGR_EXTSEL_3 | ADC_CFGR_EXTSEL_0 | ADC_CFGR_EXTEN_0)
#define LL_ADC_REG_TRIG_EXT_RISING               (ADC_CFGR_EXTEN_0)
#define LL_ADC_REG_TRIG_EXT_TIM1_TRGO2           (ADC_CFGR_EXTSEL_3 | ADC_CFGR_EXTSEL_1 | ADC_CFGR_EXTEN_0)
#define LL_ADC_REG_TRIG_EXT_TIM1_CH1             (ADC_CFGR_EXTEN_0)
#define LL_ADC_REG_TRIG_EXT_TIM1_CH2             (ADC_CFGR_EXTSEL_0 | ADC_CFGR_EXTEN_0)
#define LL_ADC_REG_TRIG_EXT_TIM1_CH3             (ADC_CFGR_EXTSEL_1 | ADC_CFGR_EXTEN_0)
#define LL_ADC_REG_TRIG_EXT_TIM2_TRGO            (ADC_CFGR_EXTSEL_3 | ADC_CFGR_EXTSEL_1 | ADC_CFGR_EXTEN_0)
#define LL_ADC_REG_TRIG_EXT_TIM2_CH1             (ADC_CFGR_EXTSEL_3 | ADC_CFGR_EXTSEL_2 | ADC_CFGR_EXTEN_0)
#define LL_ADC_REG_TRIG_EXT_TIM2_CH2             (ADC_CFGR_EXTSEL_1 | ADC_CFGR_EXTSEL_0 | ADC_CFGR_EXTEN_0)
#define LL_ADC_REG_TRIG_EXT_TIM2_CH3             (ADC_CFGR_EXTSEL_0 | ADC_CFGR_EXTEN_0)
#define LL_ADC_REG_TRIG_EXT_TIM3_TRGO            (ADC_CFGR_EXTSEL_2 | ADC_CFGR_EXTEN_0)
#define LL_ADC_REG_TRIG_EXT_TIM3_CH1             (ADC_CFGR_EXTEN_0)
#define LL_ADC_REG_TRIG_EXT_TIM3_CH4             (ADC_CFGR_EXTSEL_3 | ADC_CFGR_EXTSEL_2 | ADC_CFGR_EXTEN_0)
#define LL_ADC_REG_TRIG_EXT_TIM4_TRGO            (ADC_CFGR_EXTSEL_3 | ADC_CFGR_EXTSEL_2 | ADC_CFGR_EXTEN_0)
#define LL_ADC_REG_TRIG_EXT_TIM4_CH1             (ADC_CFGR_EXTSEL_2 | ADC_CFGR_EXTSEL_1 | ADC_CFGR_EXTEN_0)
#define LL_ADC_REG_TRIG_EXT_TIM4_CH4             (ADC_CFGR_EXTSEL_2 | ADC_CFGR_EXTSEL_0 | ADC_CFGR_EXTEN_0)
#define LL_ADC_REG_TRIG_EXT_TIM6_TRGO            (ADC_CFGR_EXTSEL_3 | ADC_CFGR_EXTSEL_2 | ADC_CFGR_EXTEN_0)
#define LL_ADC_REG_TRIG_EXT_TIM7_TRGO            (ADC_CFGR_EXTSEL_4 | ADC_CFGR_EXTSEL_3 | ADC_CFGR_EXTEN_0)
#define LL_ADC_REG_TRIG_EXT_TIM8_TRGO            (ADC_CFGR_EXTSEL_2 | ADC_CFGR_EXTSEL_1 | ADC_CFGR_EXTEN_0)
#define LL_ADC_REG_TRIG_EXT_TIM8_TRGO2           (ADC_CFGR_EXTSEL_3 | ADC_CFGR_EXTEN_0)
#define LL_ADC_REG_TRIG_EXT_TIM8_CH1             (ADC_CFGR_EXTSEL_1 | ADC_CFGR_EXTSEL_0 | ADC_CFGR_EXTEN_0)
#define LL_ADC_REG_TRIG_EXT_TIM15_TRGO           (ADC_CFGR_EXTSEL_3 | ADC_CFGR_EXTSEL_2 | ADC_CFGR_EXTEN_0)
#define LL_ADC_REG_TRIG_EXT_TIM20_TRGO           (ADC_CFGR_EXTSEL_4 | ADC_CFGR_EXTEN_0)
#define LL_ADC_REG_TRIG_EXT_TIM20_TRGO2          (ADC_CFGR_EXTSEL_4 | ADC_CFGR_EXTSEL_0 | ADC_CFGR_EXTEN_0)
#define LL_ADC_REG_TRIG_EXT_TIM20_CH1            (ADC_CFGR_EXTSEL_4 | ADC_CFGR_EXTSEL_1 | ADC_CFGR_EXTEN_0)
#define LL_ADC_REG_TRIG_EXT_TIM20_CH2            (ADC_CFGR_EXTSEL_4 | ADC_CFGR_EXTSEL_1 | ADC_CFGR_EXTEN_0)
#define LL_ADC_REG_TRIG_EXT_TIM20_CH3            (ADC_CFGR_EXTSEL_4 | ADC_CFGR_EXTSEL_2 | ADC_CFGR_EXTEN_0)
#define LL_ADC_REG_TRIG_EXT_HRTIM_TRG1           (ADC_CFGR_EXTSEL_4 | ADC_CFGR_EXTSEL_2 | ADC_CFGR_EXTEN_0)
#define LL_ADC_REG_TRIG_EXT_HRTIM_TRG2           (ADC_CFGR_EXTSEL_4 | ADC_CFGR_EXTSEL_1 | ADC_CFGR_EXTEN_0)
#define LL_ADC_REG_TRIG_EXT_HRTIM_TRG3           (ADC_CFGR_EXTSEL_4 | ADC_CFGR_EXTSEL_2 | ADC_CFGR_EXTEN_0)
#define LL_ADC_REG_TRIG_EXT_HRTIM_TRG4           (ADC_CFGR_EXTSEL_4 | ADC_CFGR_EXTSEL_2 | ADC_CFGR_EXTEN_0)
#define LL_ADC_REG_TRIG_EXT_HRTIM_TRG5           (ADC_CFGR_EXTSEL_4 | ADC_CFGR_EXTSEL_2 | ADC_CFGR_EXTEN_0)
#define LL_ADC_REG_TRIG_EXT_HRTIM_TRG6           (ADC_CFGR_EXTSEL_4 | ADC_CFGR_EXTSEL_3 | ADC_CFGR_EXTEN_0)
#define LL_ADC_REG_TRIG_EXT_HRTIM_TRG7           (ADC_CFGR_EXTSEL_4 | ADC_CFGR_EXTSEL_3 | ADC_CFGR_EXTEN_0)
#define LL_ADC_REG_TRIG_EXT_HRTIM_TRG8           (ADC_CFGR_EXTSEL_4 | ADC_CFGR_EXTSEL_3 | ADC_CFGR_EXTEN_0)
#define LL_ADC_REG_TRIG_EXT_HRTIM_TRG9           (ADC_CFGR_EXTSEL_4 | ADC_CFGR_EXTSEL_3 | ADC_CFGR_EXTEN_0)
#define LL_ADC_REG_TRIG_EXT_HRTIM_TRG10          (ADC_CFGR_EXTSEL_4 | ADC_CFGR_EXTSEL_3 | ADC_CFGR_EXTEN_0)
#define LL_ADC_REG_TRIG_EXT_EXTI_LINE11          (ADC_CFGR_EXTSEL_2 | ADC_CFGR_EXTSEL_1 | ADC_CFGR_EXTEN_0)
#define LL_ADC_REG_TRIG_EXT_EXTI_LINE2           (ADC_CFGR_EXTSEL_2 | ADC_CFGR_EXTSEL_0 | ADC_CFGR_EXTEN_0)
#define LL_ADC_REG_TRIG_EXT_LPTIM_OUT            (ADC_CFGR_EXTSEL_4 | ADC_CFGR_EXTSEL_3 | ADC_CFGR_EXTEN_0)
// The rank constants are the rank index, rank minus one. LL_ADC_REG_SetSequencerRanks decodes the register and the bit of the rank.
#define LL_ADC_REG_RANK_1                        0U
#define LL_ADC_REG_RANK_2                        1U
#define LL_ADC_REG_RANK_3                        2U
#define LL_ADC_REG_RANK_4                        3U
#define LL_ADC_REG_RANK_5                        4U
#define LL_ADC_REG_RANK_6                        5U
#define LL_ADC_REG_RANK_7                        6U
#define LL_ADC_REG_RANK_8                        7U
#define LL_ADC_REG_RANK_9                        8U
#define LL_ADC_REG_RANK_10                       9U
#define LL_ADC_REG_RANK_11                       10U
#define LL_ADC_REG_RANK_12                       11U
#define LL_ADC_REG_RANK_13                       12U
#define LL_ADC_REG_RANK_14                       13U
#define LL_ADC_REG_RANK_15                       14U
#define LL_ADC_REG_RANK_16                       15U
#define LL_ADC_REG_SEQ_SCAN_DISABLE              0U
#define LL_ADC_REG_SEQ_SCAN_ENABLE_2RANKS        1U   // The sequence length L holds the ranks minus one (RM0440 section 21.7.11).
#define LL_ADC_REG_SEQ_SCAN_ENABLE_3RANKS        2U
#define LL_ADC_REG_SEQ_SCAN_ENABLE_4RANKS        3U
#define LL_ADC_REG_SEQ_SCAN_ENABLE_5RANKS        4U
#define LL_ADC_REG_SEQ_SCAN_ENABLE_6RANKS        5U
#define LL_ADC_REG_SEQ_SCAN_ENABLE_7RANKS        6U
#define LL_ADC_REG_SEQ_SCAN_ENABLE_8RANKS        7U
#define LL_ADC_REG_SEQ_SCAN_ENABLE_9RANKS        8U
#define LL_ADC_REG_SEQ_SCAN_ENABLE_10RANKS       9U
#define LL_ADC_REG_SEQ_SCAN_ENABLE_11RANKS       10U
#define LL_ADC_REG_SEQ_SCAN_ENABLE_12RANKS       11U
#define LL_ADC_REG_SEQ_SCAN_ENABLE_13RANKS       12U
#define LL_ADC_REG_SEQ_SCAN_ENABLE_14RANKS       13U
#define LL_ADC_REG_SEQ_SCAN_ENABLE_15RANKS       14U
#define LL_ADC_REG_SEQ_SCAN_ENABLE_16RANKS       15U
#define LL_ADC_CLOCK_SYNC_PCLK_DIV4              (ADC_CCR_CKMODE_1 | ADC_CCR_CKMODE_0)
#define LL_ADC_DATA_ALIGN_LEFT                   ADC_CFGR_ALIGN
#define LL_ADC_DATA_ALIGN_RIGHT                  0U
#define LL_ADC_INJ_SEQ_DISCONT_DISABLE           0U
#define LL_ADC_REG_CONV_CONTINUOUS               (ADC_CFGR_CONT)
#define LL_ADC_REG_CONV_SINGLE                   0U
#define LL_ADC_REG_DMA_TRANSFER_NONE             0U
#define LL_ADC_REG_DMA_TRANSFER_LIMITED          ADC_CFGR_DMAEN
#define LL_ADC_REG_DMA_TRANSFER_UNLIMITED        (ADC_CFGR_DMACFG | ADC_CFGR_DMAEN)
#define LL_ADC_DMA_REG_REGULAR_DATA              0U
#define LL_ADC_REG_OVR_DATA_PRESERVED            0U
#define LL_ADC_REG_SEQ_DISCONT_DISABLE           0U
#define LL_ADC_RESOLUTION_6B                     (ADC_CFGR_RES_1 | ADC_CFGR_RES_0)
#define LL_ADC_RESOLUTION_8B                     ADC_CFGR_RES_1
#define LL_ADC_RESOLUTION_10B                    ADC_CFGR_RES_0
#define LL_ADC_RESOLUTION_12B                    0U
#define LL_ADC_LP_MODE_NONE                      0U
#define LL_ADC_OVS_DISABLE                       0U
// The channel mode is one DIFSEL bit: 0 is single-ended, 1 differential (the model's codes; the vendor's are the CALFACT masks).
#define LL_ADC_SINGLE_ENDED                      0U
#define LL_ADC_DIFFERENTIAL_ENDED                1U
// The sampling time codes of SMPx (RM0440 section 21.7.6): 2.5, 6.5, 12.5, 24.5, 47.5, 92.5, 247.5 and 640.5 ADC clock cycles.
#define LL_ADC_SAMPLINGTIME_2CYCLES_5            0U
#define LL_ADC_SAMPLINGTIME_6CYCLES_5            1U
#define LL_ADC_SAMPLINGTIME_12CYCLES_5           2U
#define LL_ADC_SAMPLINGTIME_24CYCLES_5           3U
#define LL_ADC_SAMPLINGTIME_47CYCLES_5           4U
#define LL_ADC_SAMPLINGTIME_92CYCLES_5           5U
#define LL_ADC_SAMPLINGTIME_247CYCLES_5          6U
#define LL_ADC_SAMPLINGTIME_640CYCLES_5          7U
// The injected sequence: the length is JL (bits 1:0), the trigger source JEXTSEL (bits 6:2), the edge JEXTEN (bits 8:7), and
// the channel of rank r is JSQr, 6 bits apart from bit 9. The rank constants are the rank index.
#define LL_ADC_INJ_TRIG_SOFTWARE                 0U
#define LL_ADC_INJ_TRIG_EXT_RISING               (1U << 7)
#define LL_ADC_INJ_TRIG_EXT_FALLING              (2U << 7)
#define LL_ADC_INJ_TRIG_INDEPENDENT              0U
#define LL_ADC_INJ_SEQ_SCAN_DISABLE              0U
#define LL_ADC_INJ_SEQ_SCAN_ENABLE_2RANKS        1U
#define LL_ADC_INJ_SEQ_SCAN_ENABLE_3RANKS        2U
#define LL_ADC_INJ_SEQ_SCAN_ENABLE_4RANKS        3U
#define LL_ADC_INJ_RANK_1                        0U
#define LL_ADC_INJ_RANK_2                        1U
#define LL_ADC_INJ_RANK_3                        2U
#define LL_ADC_INJ_RANK_4                        3U
#define LL_ADC_AWD1                              1U
#define LL_ADC_AWD2                              2U
#define LL_ADC_AWD3                              3U
// LL_ADC_Init refuses while the ADC is enabled (the vendor checks ADEN, RM0440 section 21.4.10). It writes RES and ALIGN (CFGR, section 21.7.4).
inline ErrorStatus LL_ADC_Init(ADC_TypeDef *adc, LL_ADC_InitTypeDef *init) {
	if ((adc->CR & ADC_CR_ADEN) != 0U) {
		return ERROR;
	}

	adc->CFGR = (adc->CFGR & ~(ADC_CFGR_RES_Msk | ADC_CFGR_ALIGN | ADC_CFGR_AUTDLY)) | init->Resolution | init->DataAlignment | init->LowPowerMode;
	return SUCCESS;
}

// LL_ADC_CommonInit refuses while an ADC of the common group is enabled (the vendor checks every instance, RM0440 section 21.4.3). The
// model keeps one common group for the five instances. It writes CKMODE, the clock of the common group.
inline ErrorStatus LL_ADC_CommonInit(ADC_Common_TypeDef *common, LL_ADC_CommonInitTypeDef *init) {
	if ((simAdc1.CR & ADC_CR_ADEN) != 0U || (simAdc2.CR & ADC_CR_ADEN) != 0U || (simAdc3.CR & ADC_CR_ADEN) != 0U ||
		(simAdc4.CR & ADC_CR_ADEN) != 0U || (simAdc5.CR & ADC_CR_ADEN) != 0U) {
		return ERROR;
	}

	common->CCR = (common->CCR & ~ADC_CCR_CKMODE_Msk) | init->CommonClock;
	return SUCCESS;
}

// The regular-group setters (RM0440 sections 21.7.4 and 21.7.11). Each writes its field and nothing else.
inline void LL_ADC_REG_SetTriggerSource(ADC_TypeDef *adc, uint32 source) {
	adc->CFGR = (adc->CFGR & ~(ADC_CFGR_EXTEN_Msk | ADC_CFGR_EXTSEL_Msk)) | source;
}

inline void LL_ADC_REG_SetSequencerLength(ADC_TypeDef *adc, uint32 length) {
	adc->SQR1 = (adc->SQR1 & ~ADC_SQR1_L_Msk) | (length & ADC_SQR1_L_Msk);
}

inline void LL_ADC_REG_SetSequencerDiscont(ADC_TypeDef *adc, uint32 discont) {
	adc->CFGR = (adc->CFGR & ~(ADC_CFGR_DISCEN | ADC_CFGR_DISCNUM_Msk)) | discont;
}

inline void LL_ADC_REG_SetContinuousMode(ADC_TypeDef *adc, uint32 mode) {
	adc->CFGR = (adc->CFGR & ~ADC_CFGR_CONT) | mode;
}

inline void LL_ADC_REG_SetOverrun(ADC_TypeDef *adc, uint32 overrun) {
	adc->CFGR = (adc->CFGR & ~ADC_CFGR_OVRMOD) | overrun;
}

// LL_ADC_REG_Init refuses while the ADC is enabled (RM0440 section 21.4.10). Otherwise it writes the trigger source, the sequencer length
// (SQR1 L), the discontinuous mode, the continuous mode, the DMA request and the overrun behaviour (CFGR, section 21.7.4). The trigger edge
// is then set by LL_ADC_REG_SetTriggerEdge, which the port calls after this function.
inline ErrorStatus LL_ADC_REG_Init(ADC_TypeDef *adc, LL_ADC_REG_InitTypeDef *init) {
	if ((adc->CR & ADC_CR_ADEN) != 0U) {
		return ERROR;
	}

	LL_ADC_REG_SetTriggerSource(adc, init->TriggerSource);
	LL_ADC_REG_SetSequencerLength(adc, init->SequencerLength);
	LL_ADC_REG_SetSequencerDiscont(adc, init->SequencerDiscont);
	LL_ADC_REG_SetContinuousMode(adc, init->ContinuousMode);
	LL_ADC_REG_SetOverrun(adc, init->Overrun);
	adc->CFGR = (adc->CFGR & ~(ADC_CFGR_DMAEN | ADC_CFGR_DMACFG)) | init->DMATransfer;
	return SUCCESS;
}
inline void LL_ADC_SetGainCompensation(ADC_TypeDef *, uint32) { }
inline void LL_ADC_SetOverSamplingScope(ADC_TypeDef *, uint32) { }
inline void LL_ADC_DisableDeepPowerDown(ADC_TypeDef *) { }
inline void LL_ADC_EnableInternalRegulator(ADC_TypeDef *) { }

// LL_ADC_DeInit() resets the instance it is given and no other, and records each call. A test turns simAdcDeInitFails on to make
// the reset refuse. The reset clears the registers of the instance, and its CR write is modelled as the real function makes it:
// the voltage regulator and the differential calibration bit are cleared, and deep power-down is set.
inline std::vector<ADC_TypeDef *> simAdcDeInitCalls;
inline bool simAdcDeInitFails = false;

inline ErrorStatus LL_ADC_DeInit(ADC_TypeDef *adc) {
	simAdcDeInitCalls.push_back(adc);
	if (simAdcDeInitFails) {
		return ERROR;
	}

	*adc = ADC_TypeDef{};
	adc->CR &= ~(ADC_CR_ADVREGEN | ADC_CR_ADCALDIF);
	adc->CR |= ADC_CR_DEEPPWD;
	return SUCCESS;
}

inline void LL_ADC_DisableInternalRegulator(ADC_TypeDef *adc) {
	adc->CR &= ~ADC_CR_ADVREGEN;
}
#define LL_ADC_DELAY_INTERNAL_REGUL_STAB_US 10U

// The sampling time of a channel: channels 0 to 9 are in SMPR1 and channels 10 to 18 in SMPR2, 3 bits each (RM0440 sections 21.7.6 and
// 21.7.7). The write is dropped while ADSTART or JADSTART is set (the guard of the register).
inline void LL_ADC_SetChannelSamplingTime(ADC_TypeDef *adc, uint32 channel, uint32 samplingTime) {
	if (channel < 10U) {
		uint32 shift = 3U * channel;
		adc->SMPR1 = (adc->SMPR1 & ~(7U << shift)) | (samplingTime << shift);
	} else {
		uint32 shift = 3U * (channel - 10U);
		adc->SMPR2 = (adc->SMPR2 & ~(7U << shift)) | (samplingTime << shift);
	}
}

// The number of DIFSEL writes the port issues, whether or not the model drops them. A test reads it to see that a write was not issued.
inline uint32 simDifselWrites = 0;

// The channel mode, one DIFSEL bit (RM0440 section 21.7.21). The write is dropped while ADEN is set, as the hardware drops it.
inline void LL_ADC_SetChannelSingleDiff(ADC_TypeDef *adc, uint32 channel, uint32 mode) {
	simDifselWrites++;
	adc->DIFSEL = (adc->DIFSEL & ~(1U << channel)) | (mode != LL_ADC_SINGLE_ENDED ? (1U << channel) : 0U);
}

// Returns the DIFSEL bit of the channel: nonzero for a differential channel, as the vendor function returns the masked bit.
inline uint32 LL_ADC_GetChannelSingleDiff(const ADC_TypeDef *adc, uint32 channel) {
	return adc->DIFSEL & (1U << channel);
}

// The regular rank: the channel is written to the 5-bit SQ field of its rank (RM0440 sections 21.7.11 to 21.7.14). Ranks 1 to 4 are in SQR1
// (SQ1 at bit 6, SQ2 at 12, SQ3 at 18, SQ4 at 24), ranks 5 to 9 in SQR2, 10 to 14 in SQR3, and 15 and 16 in SQR4, each 6 bits apart from bit 0.
// The write is dropped while ADSTART is set (the guard of the register).
inline void LL_ADC_REG_SetSequencerRanks(ADC_TypeDef *adc, uint32 rank, uint32 channel) {
	uint32 number = rank + 1U;
	if (number <= 4U) {
		uint32 shift = 6U * number;
		adc->SQR1 = (adc->SQR1 & ~(0x1FU << shift)) | (channel << shift);
	} else if (number <= 9U) {
		uint32 shift = 6U * (number - 5U);
		adc->SQR2 = (adc->SQR2 & ~(0x1FU << shift)) | (channel << shift);
	} else if (number <= 14U) {
		uint32 shift = 6U * (number - 10U);
		adc->SQR3 = (adc->SQR3 & ~(0x1FU << shift)) | (channel << shift);
	} else {
		uint32 shift = 6U * (number - 15U);
		adc->SQR4 = (adc->SQR4 & ~(0x1FU << shift)) | (channel << shift);
	}
}
inline void LL_ADC_StartCalibration(ADC_TypeDef *, uint32) { }
inline uint32 LL_ADC_IsCalibrationOnGoing(ADC_TypeDef *) { return 0; }

inline uint32 LL_ADC_IsEnabled(ADC_TypeDef *adc) { return (adc->CR & ADC_CR_ADEN) != 0; }
inline void LL_ADC_Enable(ADC_TypeDef *adc) {
	adc->CR |= ADC_CR_ADEN;
	adc->ISR |= ADC_ISR_ADRDY;
}

// A software start ends the conversion at once unless a test turns this off, which leaves the end-of-conversion flag down.
inline bool simConversionCompletes = true;

// The DMA request bits (DMAEN and DMACFG) as they stood when the last regular conversion started. A test reads it to see the
// request a conversion ran with.
inline uint32 simDmaModeAtStart = 0;

// Each start command of the regular group is counted, so a test sees how often a stop window started it again.
inline uint32 simRegularStarts = 0;

inline void LL_ADC_REG_StartConversion(ADC_TypeDef *adc) {
	simRegularStarts++;
	adc->CR |= ADC_CR_ADSTART;
	simDmaModeAtStart = adc->CFGR & (ADC_CFGR_DMAEN | ADC_CFGR_DMACFG);
	if (simConversionCompletes) {
		adc->ISR |= ADC_ISR_EOC;
	}
}
inline uint32 LL_ADC_REG_IsTriggerSourceSWStart(ADC_TypeDef *adc) { return (adc->CFGR & ADC_CFGR_EXTEN_Msk) == LL_ADC_REG_TRIG_SOFTWARE; }
inline void LL_ADC_REG_SetTriggerEdge(ADC_TypeDef *adc, uint32 edge) { adc->CFGR = (adc->CFGR & ~ADC_CFGR_EXTEN_Msk) | edge; }
// ADSTP (RM0440 section 21.4.17) stops the regular conversion, and the hardware clears ADSTP and ADSTART when that is done. The command
// is effective only while ADSTART is set (RM0440 section 21.7.3), so it is ignored otherwise. A test turns simStopCompletes off to keep the
// stop from finishing. simStopPollsToFinish is how many polls of ADSTART or ADSTP still see the stop running: 0 finishes it at the command,
// and a test sets a number to have the stop complete later, while the software polls it. Each stop command is counted.
inline bool simStopCompletes = true;
inline uint32 simStopPollsToFinish = 0;
inline uint32 simStopPollsLeft = 0;
inline uint32 simRegularStops = 0;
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

// Polling ADSTART advances the simulated clock, so a bounded wait for the stop can time out, as the flag polls do.
inline uint32 LL_ADC_REG_IsConversionOngoing(ADC_TypeDef *adc) {
	SimPollRegularStatus(adc);
	return (adc->CR & ADC_CR_ADSTART) != 0 ? 1U : 0U;
}

inline uint32 LL_ADC_REG_IsStopConversionOngoing(ADC_TypeDef *adc) {
	SimPollRegularStatus(adc);
	return (adc->CR & ADC_CR_ADSTP) != 0 ? 1U : 0U;
}

// The end of a regular sequence (RM0440 section 21.4.15). In single mode with a software trigger the hardware clears ADSTART here. A test calls
// it for the last conversion of such a group. A hardware trigger, or continuous mode, leaves ADSTART set.
inline void SimEndRegularSequence(ADC_TypeDef *adc) {
	adc->ISR |= ADC_ISR_EOS;
	if ((adc->CFGR & ADC_CFGR_CONT) == 0U && (adc->CFGR & ADC_CFGR_EXTEN_Msk) == 0U) {
		adc->CR &= ~ADC_CR_ADSTART;
	}
}

// A hardware trigger edge (RM0440 section 21.4.18). It starts a conversion only while ADSTART is set and no stop is pending, and returns
// whether it did, so a test sees that a trigger after an abort converts nothing.
inline bool SimHardwareTriggerEvent(ADC_TypeDef *adc) {
	if ((adc->CR & (ADC_CR_ADSTART | ADC_CR_ADSTP)) != ADC_CR_ADSTART || (adc->CFGR & ADC_CFGR_EXTEN_Msk) == 0U) {
		return false;
	}
	adc->ISR |= ADC_ISR_EOC;
	return true;
}
inline uint16 LL_ADC_REG_ReadConversionData12(ADC_TypeDef *adc) { return static_cast<uint16>(adc->DR); }

// The DMA request mode, written to DMAEN and DMACFG (RM0440 section 21.7.4). NONE clears both.
// The hardware ignores a write of DMACFG and DMAEN while ADSTART or JADSTART is set (RM0440 section 21.7.4), so the model drops it too.
inline void LL_ADC_REG_SetDMATransfer(ADC_TypeDef *adc, uint32 transfer) {
	if ((adc->CR & (ADC_CR_ADSTART | ADC_CR_JADSTART)) != 0U) {
		return;
	}

	adc->CFGR = (adc->CFGR & ~(ADC_CFGR_DMAEN | ADC_CFGR_DMACFG)) | transfer;
}
inline uint32 LL_ADC_REG_GetDMATransfer(ADC_TypeDef *adc) { return adc->CFGR & (ADC_CFGR_DMAEN | ADC_CFGR_DMACFG); }

// The address the DMA reads the regular data from: the ADC_DR register (RM0440 section 21.7.15).
inline uint32 LL_ADC_DMA_GetRegAddr(ADC_TypeDef *adc, uint32) {
	return static_cast<uint32>(reinterpret_cast<std::uintptr_t>(&adc->DR));
}

// The injected group. A software start sets JADSTART and, as a completed group, the end-of-sequence flag.
inline void LL_ADC_INJ_SetTriggerSource(ADC_TypeDef *adc, uint32 source) {
	adc->JSQR = (adc->JSQR & ~ADC_JSQR_JEXTSEL_Msk) | ((source & 0x1FU) << 2);
}

inline void LL_ADC_INJ_SetTriggerEdge(ADC_TypeDef *adc, uint32 edge) {
	adc->JSQR = (adc->JSQR & ~ADC_JSQR_JEXTEN_Msk) | edge;
}

inline void LL_ADC_INJ_SetSequencerLength(ADC_TypeDef *adc, uint32 length) {
	adc->JSQR = (adc->JSQR & ~ADC_JSQR_JL_Msk) | (length & 3U);
}

inline void LL_ADC_INJ_SetSequencerRanks(ADC_TypeDef *adc, uint32 rank, uint32 channel) {
	uint32 shift = ADC_JSQR_JSQ1_Pos + 6U * rank;
	adc->JSQR = (adc->JSQR & ~(0x1FU << shift)) | ((channel & 0x1FU) << shift);
}

inline uint32 simInjectedStarts = 0;

inline void LL_ADC_INJ_StartConversion(ADC_TypeDef *adc) {
	simInjectedStarts++;
	adc->CR |= ADC_CR_JADSTART;
	if (simConversionCompletes) {
		adc->ISR |= ADC_ISR_JEOS | ADC_ISR_JEOC;
	}
}

// JADSTP stops the injected conversion, and the hardware clears JADSTP and JADSTART when that is done (RM0440 section 21.4.17). A test
// turns simInjectedStopCompletes off to keep the stop from finishing. Each stop command is counted.
inline bool simInjectedStopCompletes = true;
inline uint32 simInjectedStops = 0;

inline void LL_ADC_INJ_StopConversion(ADC_TypeDef *adc) {
	simInjectedStops++;
	adc->CR |= ADC_CR_JADSTP;
	if (simInjectedStopCompletes) {
		adc->CR &= ~(ADC_CR_JADSTART | ADC_CR_JADSTP);
	}
}

// Polling JADSTART advances the simulated clock, so a bounded wait for the injected stop can time out.
inline uint32 LL_ADC_INJ_IsConversionOngoing(ADC_TypeDef *adc) {
	SimStepTick();
	return (adc->CR & ADC_CR_JADSTART) != 0 ? 1U : 0U;
}

inline uint16 LL_ADC_INJ_ReadConversionData12(ADC_TypeDef *adc, uint32 rank) { return static_cast<uint16>(adc->JDR[rank]); }

inline uint32 LL_ADC_IsActiveFlag_EOC(ADC_TypeDef *adc) {
	SimStepTick();
	return (adc->ISR & ADC_ISR_EOC) != 0;
}
inline uint32 LL_ADC_IsActiveFlag_JEOS(ADC_TypeDef *adc) {
	SimStepTick();
	return (adc->ISR & ADC_ISR_JEOS) != 0;
}
inline uint32 LL_ADC_IsActiveFlag_OVR(ADC_TypeDef *adc) { return (adc->ISR & ADC_ISR_OVR) != 0; }
inline uint32 LL_ADC_IsActiveFlag_AWD1(ADC_TypeDef *adc) { return (adc->ISR & ADC_ISR_AWD1) != 0; }
inline uint32 LL_ADC_IsActiveFlag_AWD2(ADC_TypeDef *adc) { return (adc->ISR & ADC_ISR_AWD2) != 0; }
inline uint32 LL_ADC_IsActiveFlag_AWD3(ADC_TypeDef *adc) { return (adc->ISR & ADC_ISR_AWD3) != 0; }
inline uint32 LL_ADC_IsActiveFlag_EOSMP(ADC_TypeDef *adc) { return (adc->ISR & ADC_ISR_EOSMP) != 0; }

inline uint32 LL_ADC_IsEnabledIT_EOC(ADC_TypeDef *adc) { return (adc->IER & ADC_IER_EOCIE) != 0; }
inline uint32 LL_ADC_IsEnabledIT_OVR(ADC_TypeDef *adc) { return (adc->IER & ADC_IER_OVRIE) != 0; }
inline uint32 LL_ADC_IsEnabledIT_JEOS(ADC_TypeDef *adc) { return (adc->IER & ADC_IER_JEOSIE) != 0; }
inline uint32 LL_ADC_IsEnabledIT_AWD1(ADC_TypeDef *adc) { return (adc->IER & ADC_IER_AWD1IE) != 0; }
inline uint32 LL_ADC_IsEnabledIT_AWD2(ADC_TypeDef *adc) { return (adc->IER & ADC_IER_AWD2IE) != 0; }
inline uint32 LL_ADC_IsEnabledIT_AWD3(ADC_TypeDef *adc) { return (adc->IER & ADC_IER_AWD3IE) != 0; }
inline uint32 LL_ADC_IsEnabledIT_EOSMP(ADC_TypeDef *adc) { return (adc->IER & ADC_IER_EOSMPIE) != 0; }

inline void LL_ADC_ClearFlag_EOC(ADC_TypeDef *adc) { adc->ISR &= ~ADC_ISR_EOC; }
inline void LL_ADC_ClearFlag_EOS(ADC_TypeDef *adc) { adc->ISR &= ~ADC_ISR_EOS; }
inline void LL_ADC_ClearFlag_OVR(ADC_TypeDef *adc) { adc->ISR &= ~ADC_ISR_OVR; }
inline void LL_ADC_ClearFlag_JEOS(ADC_TypeDef *adc) { adc->ISR &= ~ADC_ISR_JEOS; }
inline void LL_ADC_ClearFlag_AWD1(ADC_TypeDef *adc) { adc->ISR &= ~ADC_ISR_AWD1; }
inline void LL_ADC_ClearFlag_AWD2(ADC_TypeDef *adc) { adc->ISR &= ~ADC_ISR_AWD2; }
inline void LL_ADC_ClearFlag_AWD3(ADC_TypeDef *adc) { adc->ISR &= ~ADC_ISR_AWD3; }
inline void LL_ADC_EnableIT_AWD1(ADC_TypeDef *adc) { adc->IER |= ADC_IER_AWD1IE; }
inline void LL_ADC_EnableIT_AWD2(ADC_TypeDef *adc) { adc->IER |= ADC_IER_AWD2IE; }
inline void LL_ADC_EnableIT_AWD3(ADC_TypeDef *adc) { adc->IER |= ADC_IER_AWD3IE; }
inline void LL_ADC_DisableIT_AWD1(ADC_TypeDef *adc) { adc->IER &= ~ADC_IER_AWD1IE; }
inline void LL_ADC_DisableIT_AWD2(ADC_TypeDef *adc) { adc->IER &= ~ADC_IER_AWD2IE; }
inline void LL_ADC_DisableIT_AWD3(ADC_TypeDef *adc) { adc->IER &= ~ADC_IER_AWD3IE; }
inline void LL_ADC_ClearFlag_EOSMP(ADC_TypeDef *adc) { adc->ISR &= ~ADC_ISR_EOSMP; }

inline void LL_ADC_EnableIT_EOC(ADC_TypeDef *adc) { adc->IER |= ADC_IER_EOCIE; }
inline void LL_ADC_EnableIT_OVR(ADC_TypeDef *adc) { adc->IER |= ADC_IER_OVRIE; }
inline void LL_ADC_EnableIT_JEOS(ADC_TypeDef *adc) { adc->IER |= ADC_IER_JEOSIE; }
inline void LL_ADC_EnableIT_EOSMP(ADC_TypeDef *adc) { adc->IER |= ADC_IER_EOSMPIE; }
inline void LL_ADC_DisableIT_EOC(ADC_TypeDef *adc) { adc->IER &= ~ADC_IER_EOCIE; }
inline void LL_ADC_DisableIT_OVR(ADC_TypeDef *adc) { adc->IER &= ~ADC_IER_OVRIE; }
inline void LL_ADC_DisableIT_JEOS(ADC_TypeDef *adc) { adc->IER &= ~ADC_IER_JEOSIE; }
inline void LL_ADC_DisableIT_EOSMP(ADC_TypeDef *adc) { adc->IER &= ~ADC_IER_EOSMPIE; }
