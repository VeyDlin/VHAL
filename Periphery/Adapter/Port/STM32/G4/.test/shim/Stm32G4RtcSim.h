#pragma once
// Register model of the G4 RTC, its TAMP backup registers and the clock and backup-domain bits that RTCAdapterG4.h reaches, for the
// host tests. The alarm and wakeup flags, their interrupt enables and their enables, the init mode and the calendar registers TR and
// DR are modelled. LL_RTC_DeInit() is recorded and clears the calendar, as the vendor call does, so a test sees a call that must not
// happen. The other LL calls of the adapter are declared with their vendor names and do nothing; no test relies on their results.
// Every name is one the G4 headers declare (Drivers/HAL/Inc/stm32g4xx_ll_rtc.h, stm32g4xx_ll_pwr.h, stm32g4xx_ll_exti.h and the
// CMSIS device header). The flag and enable bit positions below are the model's own, under Sim names.
#include <System/System.h>
#include <SimTick.h>
#include <cstdint>


typedef enum {
	SUCCESS = 0,
	ERROR = 1
} ErrorStatus;


// The RTC block. The field names are the vendor's; the calendar, the prescalers, the calibration and the alarm registers are plain
// storage in the model. SSR is the subsecond counter: it restarts when init mode is left, as the hardware reloads it.
struct RTC_TypeDef {
	uint32 TR = 0;
	uint32 DR = 0;
	uint32 SSR = 0;
	uint32 ICSR = 0;
	uint32 PRER = 0;
	uint32 CR = 0;
	uint32 CALR = 0;
	uint32 ALRMAR = 0;
	uint32 ALRMASSR = 0;
	uint32 ALRMBR = 0;
	uint32 ALRMBSSR = 0;
};


// The TAMP backup registers, 32 of them on the G4 chips other than the G431, G441 and G411 (the adapter reads them as an array).
struct TAMP_TypeDef {
	volatile uint32 BKP0R = 0, BKP1R = 0, BKP2R = 0, BKP3R = 0, BKP4R = 0, BKP5R = 0, BKP6R = 0, BKP7R = 0;
	volatile uint32 BKP8R = 0, BKP9R = 0, BKP10R = 0, BKP11R = 0, BKP12R = 0, BKP13R = 0, BKP14R = 0, BKP15R = 0;
	volatile uint32 BKP16R = 0, BKP17R = 0, BKP18R = 0, BKP19R = 0, BKP20R = 0, BKP21R = 0, BKP22R = 0, BKP23R = 0;
	volatile uint32 BKP24R = 0, BKP25R = 0, BKP26R = 0, BKP27R = 0, BKP28R = 0, BKP29R = 0, BKP30R = 0, BKP31R = 0;
};


inline TAMP_TypeDef simTamp;
#define TAMP (&simTamp)


// Model bits of the interrupt status register (ICSR) and of the control register (CR). A test reads them through the functions below.
inline constexpr uint32 SimIcsrAlrawf = 1U << 0;
inline constexpr uint32 SimIcsrAlrbwf = 1U << 1;
inline constexpr uint32 SimIcsrWutwf = 1U << 2;
inline constexpr uint32 SimIcsrInits = 1U << 4;
inline constexpr uint32 SimIcsrInitf = 1U << 6;
inline constexpr uint32 SimIcsrAlraf = 1U << 8;
inline constexpr uint32 SimIcsrAlrbf = 1U << 9;
inline constexpr uint32 SimIcsrWutf = 1U << 10;
inline constexpr uint32 SimIcsrRecalpf = 1U << 16;
inline constexpr uint32 SimCrAlrae = 1U << 8;
inline constexpr uint32 SimCrAlrbe = 1U << 9;
inline constexpr uint32 SimCrWute = 1U << 10;
inline constexpr uint32 SimCrAlraie = 1U << 12;
inline constexpr uint32 SimCrAlrbie = 1U << 13;
inline constexpr uint32 SimCrWutie = 1U << 14;


// The bit masks of the prescaler, the calibration and the hour format registers, in the vendor's positions.
#define RTC_PRER_PREDIV_A_Msk   (0x7FU << 16)
#define RTC_PRER_PREDIV_S_Msk   (0x7FFFU)
#define RTC_CALR_CALM_Msk       (0x1FFU)
#define RTC_CALR_CALP           (1U << 15)
#define RTC_CR_FMT              (1U << 6)

// Each entry into init mode is counted. The calendar is paused for the length of an init-mode session, so a test counts the entries
// to see whether a call paused it. The model does not count the calendar itself.
inline uint32 simRtcInitModeEntries = 0;

// Leaving init mode restarts the subsecond phase at the top of the second, as the hardware reloads the counter.
inline void SimRestartSubSecondPhase(RTC_TypeDef *rtc) { rtc->SSR = rtc->PRER & RTC_PRER_PREDIV_S_Msk; }

// The calls that LL_RTC_DeInit() makes are recorded, so a test sees whether the adapter reached it.
inline uint32 simRtcDeInitCalls = 0;
inline ErrorStatus LL_RTC_DeInit(RTC_TypeDef *rtc) {
	simRtcDeInitCalls++;
	rtc->TR = 0;
	rtc->DR = 0;
	return SUCCESS;
}


// The clock and the backup domain. A test turns the RTC clock off, as the BSP does with RCC_BDCR, and the backup access on or off.
inline bool simRtcClockEnabled = true;
inline bool simBackupAccess = false;

#define LL_APB1_GRP1_PERIPH_PWR      (1U << 28)
#define LL_APB1_GRP1_PERIPH_RTCAPB   (1U << 10)
inline uint32 LL_APB1_GRP1_IsEnabledClock(uint32 periphs) {
	return ((periphs == LL_APB1_GRP1_PERIPH_PWR) || (periphs == LL_APB1_GRP1_PERIPH_RTCAPB)) ? 1U : 0U;
}

inline void LL_PWR_EnableBkUpAccess(void) { simBackupAccess = true; }
inline void LL_PWR_DisableBkUpAccess(void) { simBackupAccess = false; }
inline uint32 LL_PWR_IsEnabledBkUpAccess(void) { return simBackupAccess ? 1U : 0U; }
inline uint32 LL_RCC_IsEnabledRTC(void) { return simRtcClockEnabled ? 1U : 0U; }


// Flags: the raw ones and the masked ones, which need their interrupt enable.
inline uint32 LL_RTC_IsActiveFlag_ALRAW(RTC_TypeDef *rtc) { return (rtc->ICSR & SimIcsrAlrawf) != 0 ? 1U : 0U; }
inline uint32 LL_RTC_IsActiveFlag_ALRBW(RTC_TypeDef *rtc) { return (rtc->ICSR & SimIcsrAlrbwf) != 0 ? 1U : 0U; }
inline uint32 LL_RTC_IsActiveFlag_WUTW(RTC_TypeDef *rtc) { return (rtc->ICSR & SimIcsrWutwf) != 0 ? 1U : 0U; }
inline uint32 LL_RTC_IsActiveFlag_INIT(RTC_TypeDef *rtc) { return (rtc->ICSR & SimIcsrInitf) != 0 ? 1U : 0U; }
inline uint32 LL_RTC_IsActiveFlag_INITS(RTC_TypeDef *rtc) { return (rtc->ICSR & SimIcsrInits) != 0 ? 1U : 0U; }
inline uint32 LL_RTC_IsActiveFlag_RECALP(RTC_TypeDef *rtc) { return (rtc->ICSR & SimIcsrRecalpf) != 0 ? 1U : 0U; }
inline uint32 LL_RTC_IsActiveFlag_ALRAM(RTC_TypeDef *rtc) {
	return ((rtc->ICSR & SimIcsrAlraf) != 0 && (rtc->CR & SimCrAlraie) != 0) ? 1U : 0U;
}
inline uint32 LL_RTC_IsActiveFlag_ALRBM(RTC_TypeDef *rtc) {
	return ((rtc->ICSR & SimIcsrAlrbf) != 0 && (rtc->CR & SimCrAlrbie) != 0) ? 1U : 0U;
}
inline uint32 LL_RTC_IsActiveFlag_WUTM(RTC_TypeDef *rtc) {
	return ((rtc->ICSR & SimIcsrWutf) != 0 && (rtc->CR & SimCrWutie) != 0) ? 1U : 0U;
}

inline void LL_RTC_ClearFlag_ALRA(RTC_TypeDef *rtc) { rtc->ICSR &= ~SimIcsrAlraf; }
inline void LL_RTC_ClearFlag_ALRB(RTC_TypeDef *rtc) { rtc->ICSR &= ~SimIcsrAlrbf; }
inline void LL_RTC_ClearFlag_WUT(RTC_TypeDef *rtc) { rtc->ICSR &= ~SimIcsrWutf; }

// Interrupt enables.
inline void LL_RTC_EnableIT_ALRA(RTC_TypeDef *rtc) { rtc->CR |= SimCrAlraie; }
inline void LL_RTC_EnableIT_ALRB(RTC_TypeDef *rtc) { rtc->CR |= SimCrAlrbie; }
inline void LL_RTC_EnableIT_WUT(RTC_TypeDef *rtc) { rtc->CR |= SimCrWutie; }
inline void LL_RTC_DisableIT_ALRA(RTC_TypeDef *rtc) { rtc->CR &= ~SimCrAlraie; }
inline void LL_RTC_DisableIT_ALRB(RTC_TypeDef *rtc) { rtc->CR &= ~SimCrAlrbie; }
inline void LL_RTC_DisableIT_WUT(RTC_TypeDef *rtc) { rtc->CR &= ~SimCrWutie; }

// Alarm and wakeup enables.
inline void LL_RTC_ALMA_Enable(RTC_TypeDef *rtc) { rtc->CR |= SimCrAlrae; }
inline void LL_RTC_ALMA_Disable(RTC_TypeDef *rtc) { rtc->CR &= ~SimCrAlrae; }
inline void LL_RTC_ALMB_Enable(RTC_TypeDef *rtc) { rtc->CR |= SimCrAlrbe; }
inline void LL_RTC_ALMB_Disable(RTC_TypeDef *rtc) { rtc->CR &= ~SimCrAlrbe; }
inline void LL_RTC_WAKEUP_Enable(RTC_TypeDef *rtc) { rtc->CR |= SimCrWute; }
inline void LL_RTC_WAKEUP_Disable(RTC_TypeDef *rtc) { rtc->CR &= ~SimCrWute; }

// Init mode: the flag is set on entry and cleared on exit, as the hardware does. Each entry is counted, and leaving restarts the phase.
inline void LL_RTC_EnableInitMode(RTC_TypeDef *rtc) {
	simRtcInitModeEntries++;
	rtc->ICSR |= SimIcsrInitf;
}
inline void LL_RTC_DisableInitMode(RTC_TypeDef *rtc) {
	if ((rtc->ICSR & SimIcsrInitf) != 0) {
		SimRestartSubSecondPhase(rtc);
	}

	rtc->ICSR &= ~SimIcsrInitf;
}
inline void LL_RTC_ExitInitMode(RTC_TypeDef *rtc) { LL_RTC_DisableInitMode(rtc); }

// The RTC alarm and wakeup register fields, in the vendor's positions.
#define RTC_ALRMAR_SU_Pos       (0U)
#define RTC_ALRMAR_MNU_Pos      (8U)
#define RTC_ALRMAR_HU_Pos       (16U)
#define RTC_ALRMAR_DU_Pos       (24U)
#define RTC_ALRMAR_MSK1         (1U << 7)
#define RTC_ALRMAR_MSK2         (1U << 15)
#define RTC_ALRMAR_MSK3         (1U << 23)
#define RTC_ALRMAR_MSK4         (1U << 31)
#define RTC_ALRMAR_WDSEL        (1U << 30)
#define RTC_ALRMASSR_MASKSS     (0xFU << 24)

// The calendar readers. The date register packs the fields as the vendor does; the model only needs them to compile.
#define __LL_RTC_GET_YEAR(RTC_DATE)     ((((RTC_DATE) >> 20U) & 0xFU) * 10U + (((RTC_DATE) >> 16U) & 0xFU))
#define __LL_RTC_GET_MONTH(RTC_DATE)    ((((RTC_DATE) >> 12U) & 0x1U) * 10U + (((RTC_DATE) >> 8U) & 0xFU))
#define __LL_RTC_GET_DAY(RTC_DATE)      ((((RTC_DATE) >> 4U) & 0x3U) * 10U + ((RTC_DATE) & 0xFU))
#define __LL_RTC_GET_WEEKDAY(RTC_DATE)  (((RTC_DATE) >> 13U) & 0x7U)
#define __LL_RTC_GET_HOUR(RTC_TIME)     ((((RTC_TIME) >> 20U) & 0x3U) * 10U + (((RTC_TIME) >> 16U) & 0xFU))
#define __LL_RTC_GET_MINUTE(RTC_TIME)   ((((RTC_TIME) >> 12U) & 0x7U) * 10U + (((RTC_TIME) >> 8U) & 0xFU))
#define __LL_RTC_GET_SECOND(RTC_TIME)   ((((RTC_TIME) >> 4U) & 0x7U) * 10U + ((RTC_TIME) & 0xFU))

// Interrupt lines of the RTC, and the EXTI pending bits the IrqHandler path clears.
#define LL_EXTI_LINE_17 (1U << 17)
#define LL_EXTI_LINE_20 (1U << 20)
inline uint32 simExtiPending = 0;
inline void LL_EXTI_ClearFlag_0_31(uint32 line) { simExtiPending &= ~line; }


// Constants of the calls the adapter passes to the stubs below. Each has its own value.
#define LL_RTC_HOURFORMAT_24HOUR            0x0000U
#define LL_RTC_TIME_FORMAT_AM_OR_24         0x0002U
#define LL_RTC_CALIB_INSERTPULSE_NONE       0x0003U
#define LL_RTC_CALIB_INSERTPULSE_SET        0x0004U
#define LL_RTC_CALIB_PERIOD_32SEC           0x0005U
#define LL_RTC_WAKEUPCLOCK_DIV_16           0x0006U
#define LL_RTC_WAKEUPCLOCK_CKSPRE           0x0007U
#define LL_RTC_WAKEUPCLOCK_CKSPRE_WUT       0x0008U


// The calls that move the calendar, the prescalers, the calibration and the wakeup counter. The adapter's paths that a test reaches
// do not depend on their results. Each is declared with its vendor name and accepts the vendor's arguments.
#define LL_RTC_STUB(NAME) \
	template<typename... Args> \
	inline uint32 NAME(Args...) { return 0; }

LL_RTC_STUB(LL_RTC_DATE_Config)
LL_RTC_STUB(LL_RTC_DATE_Get)
LL_RTC_STUB(LL_RTC_TIME_Config)
LL_RTC_STUB(LL_RTC_TIME_Get)
LL_RTC_STUB(LL_RTC_DisableWriteProtection)
LL_RTC_STUB(LL_RTC_EnableWriteProtection)
LL_RTC_STUB(LL_RTC_WAKEUP_SetAutoReload)
LL_RTC_STUB(LL_RTC_WAKEUP_SetClock)
LL_RTC_STUB(LL_RTC_CAL_SetPeriod)

#undef LL_RTC_STUB

// The subsecond counter, the prescalers, the hour format and the calibration: the model keeps what the port writes, so a test reads it
// back. The vendor names and the vendor bit positions are used.
inline uint32 LL_RTC_TIME_GetSubSecond(const RTC_TypeDef *rtc) { return rtc->SSR; }
inline uint32 LL_RTC_GetSynchPrescaler(const RTC_TypeDef *rtc) { return rtc->PRER & RTC_PRER_PREDIV_S_Msk; }
inline uint32 LL_RTC_GetAsynchPrescaler(const RTC_TypeDef *rtc) { return (rtc->PRER & RTC_PRER_PREDIV_A_Msk) >> 16; }
inline void LL_RTC_SetAsynchPrescaler(RTC_TypeDef *rtc, uint32 value) {
	rtc->PRER = (rtc->PRER & ~RTC_PRER_PREDIV_A_Msk) | ((value << 16) & RTC_PRER_PREDIV_A_Msk);
}
inline void LL_RTC_SetSynchPrescaler(RTC_TypeDef *rtc, uint32 value) {
	rtc->PRER = (rtc->PRER & ~RTC_PRER_PREDIV_S_Msk) | (value & RTC_PRER_PREDIV_S_Msk);
}
// The hour format as the vendor reads it: the FMT bit, which is 0 for 24 hours and RTC_CR_FMT for AM/PM.
#define LL_RTC_HOURFORMAT_AMPM          (RTC_CR_FMT)
inline uint32 LL_RTC_GetHourFormat(const RTC_TypeDef *rtc) { return rtc->CR & RTC_CR_FMT; }
inline void LL_RTC_SetHourFormat(RTC_TypeDef *rtc, uint32 format) {
	rtc->CR = (rtc->CR & ~RTC_CR_FMT) | (format & RTC_CR_FMT);
}
inline void LL_RTC_CAL_SetMinus(RTC_TypeDef *rtc, uint32 count) {
	rtc->CALR = (rtc->CALR & ~RTC_CALR_CALM_Msk) | (count & RTC_CALR_CALM_Msk);
}
inline void LL_RTC_CAL_SetPulse(RTC_TypeDef *rtc, uint32 pulse) {
	rtc->CALR = (pulse == LL_RTC_CALIB_INSERTPULSE_SET) ? (rtc->CALR | RTC_CALR_CALP) : (rtc->CALR & ~RTC_CALR_CALP);
}
