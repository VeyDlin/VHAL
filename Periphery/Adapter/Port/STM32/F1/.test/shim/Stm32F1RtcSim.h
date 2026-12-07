#pragma once
// Register model of the STM32F1 RTC for the host tests: RTC (CRH, CRL, PRL, CNT, ALR, the divider), the backup registers, the
// PWR DBP bit, the RCC backup-domain control register, the PWR and BKP clock enables, and EXTI line 17. The names and the bit
// values are those of the F1 CMSIS and LL headers; nothing else is modelled.
//
// Two checks that the hardware makes are counted rather than ignored: a write to the counter, the prescaler or the alarm
// outside configuration mode (CNF clear) is a configuration violation, and a write to the RTC or to a backup entry with DBP
// clear is a backup violation. The counter halves are proxies, so a test can make the counter carry between the CNTH and
// CNTL reads (simTearAtLowRead), which is the case the read protocol must handle.
#include <System/System.h>


// RTC_CRL and RTC_CRH bits.
#define RTC_CRL_SECF        (1U << 0)
#define RTC_CRL_ALRF        (1U << 1)
#define RTC_CRL_OWF         (1U << 2)
#define RTC_CRL_RSF         (1U << 3)
#define RTC_CRL_CNF         (1U << 4)
#define RTC_CRL_RTOFF       (1U << 5)
#define RTC_CRH_ALRIE       (1U << 1)

// PWR_CR.DBP, RCC_BDCR and the clock enables the adapter reads.
#define PWR_CR_DBP          (1U << 8)
#define RCC_BDCR_RTCSEL     (0x3U << 8)
#define RCC_BDCR_RTCSEL_LSE (0x1U << 8)
#define RCC_BDCR_RTCEN      (1U << 15)
#define LL_RCC_RTC_CLKSOURCE_NONE 0x00000000U
#define LL_APB1_GRP1_PERIPH_BKP (1U << 27)
#define LL_APB1_GRP1_PERIPH_PWR (1U << 28)

// EXTI line 17 is the RTC alarm.
#define LL_EXTI_LINE_17 (1U << 17)

// The backup entry used for the time marker and the user registers.
#define LL_RTC_BKP_DR1 (0x00000001U)


// Counter halves. Reading CNTL when a carry is armed moves the counter on by one second, so CNTH read before it and CNTH read
// after it differ, as they do when the low half wraps between two reads.
inline uint32 simCounter = 0;
inline uint32 simTearAtLowRead = 0;
inline uint32 simDivider = 0;

struct SimCounterHigh {
	operator uint32() const {
		return (simCounter >> 16) & 0xFFFFU;
	}
};


struct SimCounterLow {
	operator uint32() const {
		uint32 low = simCounter & 0xFFFFU;
		if (simTearAtLowRead != 0) {
			simTearAtLowRead = 0;
			simCounter = (simCounter | 0xFFFFU) + 1U;
		}

		return low;
	}
};


// The write-only registers (RM0008 18.4.3 for PRLH and PRLL, 18.4.6 for ALRH and ALRL). A write stores the value. A read does not return
// the written value, the manual does not say what it returns, so the model returns 0 and counts the read as a violation. A port that
// reads one of them is therefore caught by the tests.
inline uint32 simWriteOnlyReadViolations = 0;

struct SimWriteOnlyRegister {
	uint32 stored = 0;

	SimWriteOnlyRegister& operator=(uint32 value) {
		stored = value;
		return *this;
	}

	operator uint32() const {
		simWriteOnlyReadViolations++;
		return 0;
	}
};


struct RTC_TypeDef {
	uint32 CRH = 0;
	uint32 CRL = RTC_CRL_RTOFF;
	SimWriteOnlyRegister PRLH;
	SimWriteOnlyRegister PRLL;
	SimCounterHigh CNTH;
	SimCounterLow CNTL;
	SimWriteOnlyRegister ALRH;
	SimWriteOnlyRegister ALRL;
};


struct BKP_TypeDef {
	uint32 unused = 0;
};


struct PWR_TypeDef {
	uint32 CR = 0;
	uint32 CSR = 0;
};


struct RCC_TypeDef {
	uint32 BDCR = 0;
	uint32 CSR = 0;
};


struct EXTI_TypeDef {
	uint32 PR = 0;
};


inline RTC_TypeDef simRtc;
inline BKP_TypeDef simBkpDevice;
inline PWR_TypeDef simPwr;
inline RCC_TypeDef simRcc;
inline EXTI_TypeDef simExti;
#define RTC (&simRtc)
#define BKP (&simBkpDevice)
#define PWR (&simPwr)
#define RCC (&simRcc)
#define EXTI (&simExti)

// The backup entries DR1 to DR42, 16 bits each.
inline uint32 simDr[43] = {};

// The clock enables of APB1ENR.
inline uint32 simApb1Enabled = 0;

// Violations and write counts.
inline uint32 simConfigViolations = 0;
inline uint32 simBackupViolations = 0;
inline uint32 simRtcWrites = 0;
inline uint32 simBackupWrites = 0;
// Each entry into configuration mode, which DisableWriteProtection makes. A call that writes nothing may still enter it, so a test
// counts the entries as well as the writes.
inline uint32 simRtcConfigEntries = 0;


inline uint32 LL_APB1_GRP1_IsEnabledClock(uint32 Periphs) {
	return (simApb1Enabled & Periphs) == Periphs ? 1U : 0U;
}


inline uint32 LL_RCC_GetRTCClockSource(void) {
	return simRcc.BDCR & RCC_BDCR_RTCSEL;
}


inline uint32 LL_RCC_IsEnabledRTC(void) {
	return (simRcc.BDCR & RCC_BDCR_RTCEN) != 0 ? 1U : 0U;
}


inline void LL_PWR_EnableBkUpAccess(void) {
	simPwr.CR |= PWR_CR_DBP;
}


inline void LL_PWR_DisableBkUpAccess(void) {
	simPwr.CR &= ~PWR_CR_DBP;
}


// Counts a write to a counter, prescaler or alarm register. CNF must be set and DBP must be set.
inline void SimCheckConfigWrite(const RTC_TypeDef* RTCx) {
	simRtcWrites++;
	if ((RTCx->CRL & RTC_CRL_CNF) == 0) {
		simConfigViolations++;
	}

	if ((simPwr.CR & PWR_CR_DBP) == 0) {
		simBackupViolations++;
	}
}


// CNF is set by DisableWriteProtection and cleared by EnableWriteProtection, as the F1 LL names have it.
inline void LL_RTC_DisableWriteProtection(RTC_TypeDef* RTCx) {
	simRtcConfigEntries++;
	RTCx->CRL |= RTC_CRL_CNF;
}


inline void LL_RTC_EnableWriteProtection(RTC_TypeDef* RTCx) {
	RTCx->CRL &= ~RTC_CRL_CNF;
}


inline uint32 LL_RTC_IsActiveFlag_RTOF(RTC_TypeDef* RTCx) {
	return (RTCx->CRL & RTC_CRL_RTOFF) == RTC_CRL_RTOFF ? 1U : 0U;
}


inline uint32 LL_RTC_IsActiveFlag_RS(RTC_TypeDef* RTCx) {
	return (RTCx->CRL & RTC_CRL_RSF) == RTC_CRL_RSF ? 1U : 0U;
}


inline uint32 LL_RTC_IsActiveFlag_ALR(RTC_TypeDef* RTCx) {
	return (RTCx->CRL & RTC_CRL_ALRF) == RTC_CRL_ALRF ? 1U : 0U;
}


// Flags are cleared by a read-modify-write, which does not touch CNF.
inline void LL_RTC_ClearFlag_ALR(RTC_TypeDef* RTCx) {
	RTCx->CRL &= ~RTC_CRL_ALRF;
}


inline void LL_RTC_EnableIT_ALR(RTC_TypeDef* RTCx) {
	RTCx->CRH |= RTC_CRH_ALRIE;
}


inline void LL_RTC_DisableIT_ALR(RTC_TypeDef* RTCx) {
	RTCx->CRH &= ~RTC_CRH_ALRIE;
}


inline uint32 LL_RTC_IsEnabledIT_ALR(RTC_TypeDef* RTCx) {
	return (RTCx->CRH & RTC_CRH_ALRIE) == RTC_CRH_ALRIE ? 1U : 0U;
}


inline void LL_RTC_SetAsynchPrescaler(RTC_TypeDef* RTCx, uint32 AsynchPrescaler) {
	SimCheckConfigWrite(RTCx);
	RTCx->PRLH = (AsynchPrescaler >> 16) & 0xFU;
	RTCx->PRLL = AsynchPrescaler & 0xFFFFU;
}


inline uint32 LL_RTC_GetDivider(RTC_TypeDef* RTCx) {
	(void)RTCx;
	return simDivider;
}


inline void LL_RTC_TIME_Set(RTC_TypeDef* RTCx, uint32 TimeCounter) {
	SimCheckConfigWrite(RTCx);
	simCounter = TimeCounter;
}


inline void LL_RTC_ALARM_Set(RTC_TypeDef* RTCx, uint32 AlarmCounter) {
	SimCheckConfigWrite(RTCx);
	RTCx->ALRH = (AlarmCounter >> 16) & 0xFFFFU;
	RTCx->ALRL = AlarmCounter & 0xFFFFU;
}


inline void LL_RTC_BKP_SetRegister(BKP_TypeDef* BKPx, uint32 BackupRegister, uint32 Data) {
	(void)BKPx;
	simBackupWrites++;
	if ((simPwr.CR & PWR_CR_DBP) == 0) {
		simBackupViolations++;
	}

	simDr[BackupRegister] = Data & 0xFFFFU;
}


inline uint32 LL_RTC_BKP_GetRegister(BKP_TypeDef* BKPx, uint32 BackupRegister) {
	(void)BKPx;
	return simDr[BackupRegister] & 0xFFFFU;
}


// The pending bits are cleared by writing one to them.
inline void LL_EXTI_ClearFlag_0_31(uint32 ExtiLine) {
	simExti.PR &= ~ExtiLine;
}
