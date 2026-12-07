#pragma once
// Register model of the G0 RTC, the backup registers of TAMP, and the EXTI line of the RTC alarms, for the host tests (RM0444, the RTC
// and TAMP sections). It has the CMSIS names of the registers and bits that RTCAdapterG0.h reaches, the LL functions with their
// vendor signatures, and nothing else. The calendar (TR and DR), the prescalers, the calibration, the alarm and wakeup registers and
// the backup registers hold what the port writes, so a test can read them back. The register and bit names are the vendor's, and their
// bit positions are the device's. The LL constants that select a mode are the model's own values. LL_RTC_DeInit is modelled as the vendor writes it, and
// its calls are recorded, so a test can see that the adapter never makes it: that call clears the calendar.
#include <System/System.h>
#include <SimTick.h>
#include <cstdint>


typedef enum {
	SUCCESS = 0,
	ERROR = 1
} ErrorStatus;


// ICSR bits: the init mode and its status, the writable flags, and the calibration flag.
#define RTC_ICSR_ALRAWF      (1U << 0)
#define RTC_ICSR_ALRBWF      (1U << 1)
#define RTC_ICSR_WUTWF       (1U << 2)
#define RTC_ICSR_INITS       (1U << 4)
#define RTC_ICSR_RSF         (1U << 5)
#define RTC_ICSR_INITF       (1U << 6)
#define RTC_ICSR_RECALPF     (1U << 16)

// SR bits: the alarm and wakeup flags.
#define RTC_SR_ALRAF         (1U << 0)
#define RTC_SR_ALRBF         (1U << 1)
#define RTC_SR_WUTF          (1U << 2)

// CR bits: the hour format, the alarm and wakeup enables and interrupt enables, and the wakeup clock select (bits 0 to 2).
#define RTC_CR_FMT          (1U << 6)
#define RTC_CR_ALRAE        (1U << 8)
#define RTC_CR_ALRBE        (1U << 9)
#define RTC_CR_WUTE         (1U << 10)
#define RTC_CR_ALRAIE       (1U << 12)
#define RTC_CR_ALRBIE       (1U << 13)
#define RTC_CR_WUTIE        (1U << 14)
#define RTC_CR_WUCKSEL_Msk (0x7U)

// PRER: the asynchronous prescaler in bits 22:16 and the synchronous one in bits 14:0.
#define RTC_PRER_PREDIV_A_Msk  (0x7FU << 16)
#define RTC_PRER_PREDIV_S_Msk  (0x7FFFU)

// CALR: the minus count in bits 8:0, the pulse bit (CALP) and the calibration period bits (CALW8 and CALW16).
#define RTC_CALR_CALM_Msk      (0x1FFU)
#define RTC_CALR_CALP           (1U << 15)
#define RTC_CALR_CALW8          (1U << 14)
#define RTC_CALR_CALW16         (1U << 13)

// Alarm registers. A set MSK bit makes that field a don't-care.
#define RTC_ALRMAR_MSK1         (1U << 7)
#define RTC_ALRMAR_SU_Pos       (0U)
#define RTC_ALRMAR_MNU_Pos      (8U)
#define RTC_ALRMAR_MSK2         (1U << 15)
#define RTC_ALRMAR_HU_Pos       (16U)
#define RTC_ALRMAR_MSK3         (1U << 23)
#define RTC_ALRMAR_DU_Pos       (24U)
#define RTC_ALRMAR_MSK4         (1U << 31)
#define RTC_ALRMAR_WDSEL        (1U << 30)
#define RTC_ALRMASSR_MASKSS     (0xFU << 24)

// The EXTI line of the RTC alarms and of the wakeup timer, in the G0 EXTI bank 0 to 31, and the pending bit that is cleared by a rising flag.
#define LL_EXTI_LINE_19         (1U << 19)
#define EXTI_RPR1_RPIF0         (1U << 0)

// The bus clock enables and the RCC RTC source flag that the port checks.
#define LL_APB1_GRP1_PERIPH_PWR (1U << 28)
#define LL_APB1_GRP1_PERIPH_RTC (1U << 10)


struct RTC_TypeDef {
	uint32 TR = 0;
	uint32 DR = 0;
	uint32 SSR = 0;
	uint32 ICSR = RTC_ICSR_ALRAWF | RTC_ICSR_ALRBWF | RTC_ICSR_WUTWF;
	uint32 SR = 0;
	uint32 PRER = 0;
	uint32 CR = 0;
	uint32 ALRMAR = 0;
	uint32 ALRMASSR = 0;
	uint32 ALRMBR = 0;
	uint32 ALRMBSSR = 0;
	uint32 WUTR = 0;
	uint32 CALR = 0;
};


// The TAMP backup registers. The five registers are in one row, as the device has them.
struct TAMP_TypeDef {
	uint32 BKP0R = 0;
	uint32 BKP1R = 0;
	uint32 BKP2R = 0;
	uint32 BKP3R = 0;
	uint32 BKP4R = 0;
};


inline RTC_TypeDef simRtc;
inline TAMP_TypeDef simTamp;
#define RTC (&simRtc)
#define TAMP (&simTamp)

// The clocks the port checks: the PWR and RTC bus clocks, and the RTC clock source. The tests turn them on, as the BSP does.
inline uint32 simApb1Clock = LL_APB1_GRP1_PERIPH_PWR | LL_APB1_GRP1_PERIPH_RTC;
inline bool simRtcClock = true;
// The backup-domain access bit of PWR_CR.DBP, which the port opens and closes around each write.
inline bool simBackupAccess = false;
// The RTC registers reached by a LL_RTC_DeInit call, in call order. The adapter must never make it.
inline uint32 simRtcDeInitCalls = 0;
// Each entry into init mode. The calendar is paused for the length of an init-mode session, so a test counts the entries to see
// whether a call paused it. The model does not count the calendar itself.
inline uint32 simRtcInitModeEntries = 0;


inline uint32 LL_APB1_GRP1_IsEnabledClock(uint32 periphs) { return simApb1Clock & periphs; }
inline uint32 LL_RCC_IsEnabledRTC() { return simRtcClock ? 1U : 0U; }
inline void LL_PWR_EnableBkUpAccess() { simBackupAccess = true; }
inline void LL_PWR_DisableBkUpAccess() { simBackupAccess = false; }
inline uint32 LL_PWR_IsEnabledBkUpAccess() { return simBackupAccess ? 1U : 0U; }


// Write protection is not modelled: the registers take their writes at once.
inline void LL_RTC_DisableWriteProtection(RTC_TypeDef *) { }
inline void LL_RTC_EnableWriteProtection(RTC_TypeDef *) { }


// Init mode and the calendar. INITF follows the enter and exit calls. A calendar write sets INITS, which stays set. Leaving init mode
// restarts the subsecond phase at the top of the second, as the hardware does when it reloads the counter.
inline void SimRestartSubSecondPhase(RTC_TypeDef *rtc) { rtc->SSR = rtc->PRER & RTC_PRER_PREDIV_S_Msk; }
inline void LL_RTC_EnableInitMode(RTC_TypeDef *rtc) {
	simRtcInitModeEntries++;
	rtc->ICSR |= RTC_ICSR_INITF;
}
inline void LL_RTC_DisableInitMode(RTC_TypeDef *rtc) {
	if ((rtc->ICSR & RTC_ICSR_INITF) != 0) {
		SimRestartSubSecondPhase(rtc);
	}

	rtc->ICSR &= ~RTC_ICSR_INITF;
}
inline void LL_RTC_ExitInitMode(RTC_TypeDef *rtc) {
	LL_RTC_DisableInitMode(rtc);
	rtc->ICSR |= RTC_ICSR_RSF;
}
inline uint32 LL_RTC_IsActiveFlag_INIT(const RTC_TypeDef *rtc) { return (rtc->ICSR & RTC_ICSR_INITF) != 0 ? 1U : 0U; }
inline uint32 LL_RTC_IsActiveFlag_INITS(const RTC_TypeDef *rtc) { return (rtc->ICSR & RTC_ICSR_INITS) != 0 ? 1U : 0U; }

#define LL_RTC_TIME_FORMAT_AM_OR_24     (0x00000000U)
#define LL_RTC_HOURFORMAT_24HOUR        (0x00000000U)

inline void LL_RTC_TIME_Config(RTC_TypeDef *rtc, uint32, uint32 hours, uint32 minutes, uint32 seconds) {
	rtc->TR = (hours << 16) | (minutes << 8) | seconds;
}


inline void LL_RTC_DATE_Config(RTC_TypeDef *rtc, uint32 weekday, uint32 day, uint32 month, uint32 year) {
	rtc->DR = (year << 16) | (weekday << 13) | (month << 8) | day;
	rtc->ICSR |= RTC_ICSR_INITS;
}


inline uint32 LL_RTC_TIME_Get(const RTC_TypeDef *rtc) { return rtc->TR; }
inline uint32 LL_RTC_TIME_GetSubSecond(const RTC_TypeDef *rtc) { return rtc->SSR; }
inline uint32 LL_RTC_DATE_Get(const RTC_TypeDef *rtc) { return rtc->DR; }

// Field readers of the TR and DR values, as the vendor macros read them: year, month, day and weekday from DR, hours, minutes and
// seconds from TR.
#define __LL_RTC_GET_YEAR(__DATE__)     (((__DATE__) >> 16U) & 0xFFU)
#define __LL_RTC_GET_MONTH(__DATE__)    (((__DATE__) >> 8U) & 0x1FU)
#define __LL_RTC_GET_DAY(__DATE__)      ((__DATE__) & 0x3FU)
#define __LL_RTC_GET_WEEKDAY(__DATE__)  (((__DATE__) >> 13U) & 0x7U)
#define __LL_RTC_GET_HOUR(__TIME__)     (((__TIME__) >> 16U) & 0x3FU)
#define __LL_RTC_GET_MINUTE(__TIME__)   (((__TIME__) >> 8U) & 0x7FU)
#define __LL_RTC_GET_SECOND(__TIME__)   ((__TIME__) & 0x7FU)


inline void LL_RTC_SetAsynchPrescaler(RTC_TypeDef *rtc, uint32 value) {
	rtc->PRER = (rtc->PRER & ~RTC_PRER_PREDIV_A_Msk) | ((value << 16) & RTC_PRER_PREDIV_A_Msk);
}


inline void LL_RTC_SetSynchPrescaler(RTC_TypeDef *rtc, uint32 value) {
	rtc->PRER = (rtc->PRER & ~RTC_PRER_PREDIV_S_Msk) | (value & RTC_PRER_PREDIV_S_Msk);
}


inline uint32 LL_RTC_GetSynchPrescaler(const RTC_TypeDef *rtc) { return rtc->PRER & RTC_PRER_PREDIV_S_Msk; }
inline uint32 LL_RTC_GetAsynchPrescaler(const RTC_TypeDef *rtc) { return (rtc->PRER & RTC_PRER_PREDIV_A_Msk) >> 16; }


// The hour format as the vendor reads it: the FMT bit, which is 0 for 24 hours and RTC_CR_FMT for AM/PM.
#define LL_RTC_HOURFORMAT_AMPM          (RTC_CR_FMT)
inline uint32 LL_RTC_GetHourFormat(const RTC_TypeDef *rtc) { return rtc->CR & RTC_CR_FMT; }
inline void LL_RTC_SetHourFormat(RTC_TypeDef *rtc, uint32 format) {
	rtc->CR = (rtc->CR & ~RTC_CR_FMT) | (format & RTC_CR_FMT);
}


// Calibration: the period, the pulse and the minus count are three fields of CALR.
#define LL_RTC_CALIB_PERIOD_32SEC       (0x00000000U)
#define LL_RTC_CALIB_INSERTPULSE_NONE   (0x00000000U)
#define LL_RTC_CALIB_INSERTPULSE_SET    (RTC_CALR_CALP)

inline void LL_RTC_CAL_SetPeriod(RTC_TypeDef *rtc, uint32 period) {
	rtc->CALR = (rtc->CALR & ~(RTC_CALR_CALW8 | RTC_CALR_CALW16)) | (period & (RTC_CALR_CALW8 | RTC_CALR_CALW16));
}


inline void LL_RTC_CAL_SetPulse(RTC_TypeDef *rtc, uint32 pulse) {
	rtc->CALR = (rtc->CALR & ~RTC_CALR_CALP) | (pulse & RTC_CALR_CALP);
}


inline void LL_RTC_CAL_SetMinus(RTC_TypeDef *rtc, uint32 count) {
	rtc->CALR = (rtc->CALR & ~RTC_CALR_CALM_Msk) | (count & RTC_CALR_CALM_Msk);
}


inline uint32 LL_RTC_IsActiveFlag_RECALP(const RTC_TypeDef *rtc) { return (rtc->ICSR & RTC_ICSR_RECALPF) != 0 ? 1U : 0U; }


// Alarms. The enables are CR bits; the writable flags are ICSR bits, set at reset and cleared by the test when it wants a wait.
inline uint32 LL_RTC_IsActiveFlag_ALRAW(const RTC_TypeDef *rtc) { return (rtc->ICSR & RTC_ICSR_ALRAWF) != 0 ? 1U : 0U; }
inline uint32 LL_RTC_IsActiveFlag_ALRBW(const RTC_TypeDef *rtc) { return (rtc->ICSR & RTC_ICSR_ALRBWF) != 0 ? 1U : 0U; }
inline uint32 LL_RTC_IsActiveFlag_WUTW(const RTC_TypeDef *rtc) { return (rtc->ICSR & RTC_ICSR_WUTWF) != 0 ? 1U : 0U; }

inline void LL_RTC_ALMA_Enable(RTC_TypeDef *rtc) { rtc->CR |= RTC_CR_ALRAE; }
inline void LL_RTC_ALMA_Disable(RTC_TypeDef *rtc) { rtc->CR &= ~RTC_CR_ALRAE; }
inline void LL_RTC_ALMB_Enable(RTC_TypeDef *rtc) { rtc->CR |= RTC_CR_ALRBE; }
inline void LL_RTC_ALMB_Disable(RTC_TypeDef *rtc) { rtc->CR &= ~RTC_CR_ALRBE; }

inline void LL_RTC_EnableIT_ALRA(RTC_TypeDef *rtc) { rtc->CR |= RTC_CR_ALRAIE; }
inline void LL_RTC_DisableIT_ALRA(RTC_TypeDef *rtc) { rtc->CR &= ~RTC_CR_ALRAIE; }
inline void LL_RTC_EnableIT_ALRB(RTC_TypeDef *rtc) { rtc->CR |= RTC_CR_ALRBIE; }
inline void LL_RTC_DisableIT_ALRB(RTC_TypeDef *rtc) { rtc->CR &= ~RTC_CR_ALRBIE; }

inline void LL_RTC_ClearFlag_ALRA(RTC_TypeDef *rtc) { rtc->SR &= ~RTC_SR_ALRAF; }
inline void LL_RTC_ClearFlag_ALRB(RTC_TypeDef *rtc) { rtc->SR &= ~RTC_SR_ALRBF; }

// The masked flags report a flag only while its interrupt is enabled, as the port's IrqHandler reads them.
inline uint32 LL_RTC_IsActiveFlag_ALRAM(const RTC_TypeDef *rtc) {
	return ((rtc->SR & RTC_SR_ALRAF) != 0 && (rtc->CR & RTC_CR_ALRAIE) != 0) ? 1U : 0U;
}
inline uint32 LL_RTC_IsActiveFlag_ALRBM(const RTC_TypeDef *rtc) {
	return ((rtc->SR & RTC_SR_ALRBF) != 0 && (rtc->CR & RTC_CR_ALRBIE) != 0) ? 1U : 0U;
}
inline uint32 LL_RTC_IsActiveFlag_WUTM(const RTC_TypeDef *rtc) {
	return ((rtc->SR & RTC_SR_WUTF) != 0 && (rtc->CR & RTC_CR_WUTIE) != 0) ? 1U : 0U;
}


// Wakeup timer. The reload is WUTR, the clock select is the low bits of CR, and the enable is WUTE.
#define LL_RTC_WAKEUPCLOCK_DIV_16       (0x00000000U)
#define LL_RTC_WAKEUPCLOCK_CKSPRE       (0x00000004U)
#define LL_RTC_WAKEUPCLOCK_CKSPRE_WUT   (0x00000006U)

inline void LL_RTC_WAKEUP_SetAutoReload(RTC_TypeDef *rtc, uint32 reload) { rtc->WUTR = reload & 0xFFFFU; }
inline void LL_RTC_WAKEUP_SetClock(RTC_TypeDef *rtc, uint32 clock) {
	rtc->CR = (rtc->CR & ~RTC_CR_WUCKSEL_Msk) | (clock & RTC_CR_WUCKSEL_Msk);
}
inline void LL_RTC_WAKEUP_Enable(RTC_TypeDef *rtc) { rtc->CR |= RTC_CR_WUTE; }
inline void LL_RTC_WAKEUP_Disable(RTC_TypeDef *rtc) { rtc->CR &= ~RTC_CR_WUTE; }
inline void LL_RTC_EnableIT_WUT(RTC_TypeDef *rtc) { rtc->CR |= RTC_CR_WUTIE; }
inline void LL_RTC_DisableIT_WUT(RTC_TypeDef *rtc) { rtc->CR &= ~RTC_CR_WUTIE; }
inline void LL_RTC_ClearFlag_WUT(RTC_TypeDef *rtc) { rtc->SR &= ~RTC_SR_WUTF; }


// EXTI pending bit of the RTC line, cleared by the port's IrqHandler. The model keeps the rising pending bits in one word.
inline uint32 simExtiRisingPending = 0;
inline void LL_EXTI_ClearRisingFlag_0_31(uint32 ExtiLine) { simExtiRisingPending &= ~ExtiLine; }


// The vendor call resets the whole calendar, so the port must not make it. The call is recorded and the registers are reset as the
// device does it, so a test that reached it would see both the count and the lost calendar.
inline ErrorStatus LL_RTC_DeInit(RTC_TypeDef *rtc) {
	simRtcDeInitCalls++;
	rtc->TR = 0;
	rtc->DR = 0;
	rtc->CR = 0;
	rtc->PRER = 0;
	rtc->ALRMAR = 0;
	rtc->ALRMBR = 0;
	return SUCCESS;
}
