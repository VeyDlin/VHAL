#pragma once
// Register model of the G0 RNG for the host tests (RM0444, the RNG section). It has the LL functions, the RCC bits and the RNG
// instance that RNGAdapterG0.h reaches, and nothing else. The test sets DRDY and DR by hand, and the seed and clock error flags.
// The RCC model holds the AHB1 clock enable and reset registers, and records each bit that a reset pulse touches, so a test sees
// which bit LL_RNG_DeInit pulsed. The bit positions are the model's own, except the RNG enable bit, which follows the device.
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
	uint32 AHBENR = 0;
	uint32 AHBRSTR = 0;
};


inline RNG_TypeDef simRng;
inline RNG_TypeDef simRngOther;
inline RCC_TypeDef simRcc;

#define RNG (&simRng)
#define RCC (&simRcc)


// Register bits the model reads or writes.
#define RNG_CR_RNGEN    (1U << 2)
#define RNG_SR_DRDY     (1U << 0)
#define RNG_SR_CECS     (1U << 1)
#define RNG_SR_SECS     (1U << 2)
#define RNG_SR_CEIS     (1U << 5)
#define RNG_SR_SEIS     (1U << 6)

#define LL_AHB1_GRP1_PERIPH_RNG   (1U << 18)
#define LL_AHB1_GRP1_PERIPH_DMA1  (1U << 0)

// The bits that a reset pulse touched, in call order. A test checks that only the RNG bit was ever pulsed.
inline uint32 simAhb1ResetPulses = 0;


inline uint32 LL_AHB1_GRP1_IsEnabledClock(uint32 periphs) { return simRcc.AHBENR & periphs; }
inline void LL_AHB1_GRP1_ForceReset(uint32 periphs) {
	simRcc.AHBRSTR |= periphs;
	simAhb1ResetPulses |= periphs;
}
inline void LL_AHB1_GRP1_ReleaseReset(uint32 periphs) { simRcc.AHBRSTR &= ~periphs; }

inline void LL_RNG_Enable(RNG_TypeDef *RNGx) { RNGx->CR |= RNG_CR_RNGEN; }
inline void LL_RNG_Disable(RNG_TypeDef *RNGx) { RNGx->CR &= ~RNG_CR_RNGEN; }

inline uint32 LL_RNG_IsActiveFlag_DRDY(const RNG_TypeDef *RNGx) {
	SimStepTick();
	return RNGx->SR & RNG_SR_DRDY;
}
inline uint32 LL_RNG_IsActiveFlag_CECS(const RNG_TypeDef *RNGx) { return RNGx->SR & RNG_SR_CECS; }
inline uint32 LL_RNG_IsActiveFlag_SECS(const RNG_TypeDef *RNGx) { return RNGx->SR & RNG_SR_SECS; }
inline uint32 LL_RNG_IsActiveFlag_CEIS(const RNG_TypeDef *RNGx) { return RNGx->SR & RNG_SR_CEIS; }
inline uint32 LL_RNG_IsActiveFlag_SEIS(const RNG_TypeDef *RNGx) { return RNGx->SR & RNG_SR_SEIS; }
inline void LL_RNG_ClearFlag_CEIS(RNG_TypeDef *RNGx) { RNGx->SR &= ~RNG_SR_CEIS; }
inline void LL_RNG_ClearFlag_SEIS(RNG_TypeDef *RNGx) { RNGx->SR &= ~RNG_SR_SEIS; }

inline uint32 LL_RNG_ReadRandData32(const RNG_TypeDef *RNGx) { return RNGx->DR; }


// The reset calls LL_RNG_DeInit made, in call order. The call pulses the RNG's own AHB1 reset bit and resets the RNG registers, as the
// vendor call does. An instance other than RNG is refused with ERROR, and its registers are left alone.
inline std::vector<const RNG_TypeDef *> simRngDeInitCalls;

inline ErrorStatus LL_RNG_DeInit(const RNG_TypeDef *RNGx) {
	simRngDeInitCalls.push_back(RNGx);
	if (RNGx != RNG) {
		return ERROR;
	}

	LL_AHB1_GRP1_ForceReset(LL_AHB1_GRP1_PERIPH_RNG);
	LL_AHB1_GRP1_ReleaseReset(LL_AHB1_GRP1_PERIPH_RNG);
	*const_cast<RNG_TypeDef *>(RNGx) = RNG_TypeDef{};
	return SUCCESS;
}
