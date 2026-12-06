#pragma once
// Register model of the G4 RNG for the host tests (RM0440 section 25). It has the LL functions, the RCC bits and the RNG instance
// that RNGAdapterG4.h reaches, and nothing else. The test sets DRDY and DR by hand, and the seed and clock error flags. The RCC
// model holds the AHB2 clock enable and reset registers, so a test sees which bit LL_RNG_DeInit pulsed.
#include <System/System.h>
#include <SimTick.h>
#include <vector>


typedef enum {
	SUCCESS = 0,
	ERROR = 1
} ErrorStatus;


struct RNG_TypeDef {
	uint32 CR = 0;
	uint32 SR = 0;
	uint32 DR = 0;
};


struct RCC_TypeDef {
	uint32 AHB2ENR = 0;
	uint32 AHB2RSTR = 0;
};


inline RNG_TypeDef simRng;
inline RCC_TypeDef simRcc;

#define RNG (&simRng)


// Register bits the model reads or writes.
#define RNG_CR_RNGEN_Pos    (2U)
#define RNG_CR_RNGEN        (1U << RNG_CR_RNGEN_Pos)
#define RNG_CR_IE           (1U << 3)
#define RNG_CR_CED          (1U << 5)
#define RNG_SR_DRDY         (1U << 0)
#define RNG_SR_CECS         (1U << 1)
#define RNG_SR_SECS         (1U << 2)
#define RNG_SR_CEIS         (1U << 5)
#define RNG_SR_SEIS         (1U << 6)

#define RCC_AHB2ENR_RNGEN       (1U << 26)
#define RCC_AHB2RSTR_RNGRST     (1U << 26)
#define RCC_AHB2RSTR_GPIOARST   (1U << 0)
#define LL_AHB2_GRP1_PERIPH_RNG RCC_AHB2ENR_RNGEN


// The reset calls LL_RNG_DeInit made, in call order, and the instance each one reset. A test sets simRngDeInitFails to make the
// call return ERROR, which leaves the registers alone.
inline std::vector<const RNG_TypeDef*> simRngDeInitCalls;
inline bool simRngDeInitFails = false;


inline uint32 LL_AHB2_GRP1_IsEnabledClock(uint32 periphs) { return simRcc.AHB2ENR & periphs; }
inline void LL_AHB2_GRP1_ForceReset(uint32 periphs) { simRcc.AHB2RSTR |= periphs; }
inline void LL_AHB2_GRP1_ReleaseReset(uint32 periphs) { simRcc.AHB2RSTR &= ~periphs; }

inline void LL_RNG_Enable(RNG_TypeDef *rngx) { rngx->CR |= RNG_CR_RNGEN; }
inline void LL_RNG_Disable(RNG_TypeDef *rngx) { rngx->CR &= ~RNG_CR_RNGEN; }

// The vendor bit is CED = 0 for enabled, so the call clears it.
inline void LL_RNG_EnableClkErrorDetect(RNG_TypeDef *rngx) { rngx->CR &= ~RNG_CR_CED; }

inline uint32 LL_RNG_IsActiveFlag_DRDY(const RNG_TypeDef *rngx) {
	SimStepTick();
	return rngx->SR & RNG_SR_DRDY;
}
inline uint32 LL_RNG_IsActiveFlag_CECS(const RNG_TypeDef *rngx) { return rngx->SR & RNG_SR_CECS; }
inline uint32 LL_RNG_IsActiveFlag_SECS(const RNG_TypeDef *rngx) { return rngx->SR & RNG_SR_SECS; }
inline uint32 LL_RNG_IsActiveFlag_CEIS(const RNG_TypeDef *rngx) { return rngx->SR & RNG_SR_CEIS; }
inline uint32 LL_RNG_IsActiveFlag_SEIS(const RNG_TypeDef *rngx) { return rngx->SR & RNG_SR_SEIS; }
inline void LL_RNG_ClearFlag_CEIS(RNG_TypeDef *rngx) { rngx->SR &= ~RNG_SR_CEIS; }
inline void LL_RNG_ClearFlag_SEIS(RNG_TypeDef *rngx) { rngx->SR &= ~RNG_SR_SEIS; }

inline uint32 LL_RNG_ReadRandData32(const RNG_TypeDef *rngx) { return rngx->DR; }


// Pulses the RNG's own AHB2 reset bit, as the vendor call does, and records the instance. The other bits of AHB2RSTR are kept.
// The registers of the RNG go back to their reset values: the vendor reset clears them.
inline ErrorStatus LL_RNG_DeInit(const RNG_TypeDef *RNGx) {
	simRngDeInitCalls.push_back(RNGx);
	if (simRngDeInitFails) {
		return ERROR;
	}

	if (RNGx != RNG) {
		return ERROR;
	}

	LL_AHB2_GRP1_ForceReset(LL_AHB2_GRP1_PERIPH_RNG);
	LL_AHB2_GRP1_ReleaseReset(LL_AHB2_GRP1_PERIPH_RNG);
	*const_cast<RNG_TypeDef*>(RNGx) = RNG_TypeDef{};
	return SUCCESS;
}
