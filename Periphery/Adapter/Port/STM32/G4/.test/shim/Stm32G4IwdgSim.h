#pragma once
// Register model of the independent watchdog (IWDG) of the STM32G4 for the host tests. The G4 IWDG is the same v1 peripheral as the
// F1, F4 and G0 ones, with the same register layout and key values, so the model has the same LL names and behaviour. Each write to
// the key register is recorded in simKeyWrites, so a test can check the order of the start and reload keys.
#include <System/System.h>
#include <SimTick.h>
#include <vector>


struct IWDG_TypeDef {
	uint32 KR = 0;
	uint32 PR = 0;
	uint32 RLR = 0;
	uint32 SR = 0;
};


inline constexpr uint32 LL_IWDG_PRESCALER_4 = 0x00000000U;
inline constexpr uint32 LL_IWDG_PRESCALER_256 = 0x00000006U;

inline constexpr uint32 SimKeyStart = 0x0000CCCCU;
inline constexpr uint32 SimKeyReload = 0x0000AAAAU;
inline constexpr uint32 SimKeyEnableAccess = 0x00005555U;

inline std::vector<uint32> simKeyWrites;


inline void LL_IWDG_Enable(IWDG_TypeDef *iwdg) {
	iwdg->KR = SimKeyStart;
	simKeyWrites.push_back(SimKeyStart);
}


inline void LL_IWDG_ReloadCounter(IWDG_TypeDef *iwdg) {
	iwdg->KR = SimKeyReload;
	simKeyWrites.push_back(SimKeyReload);
}


inline void LL_IWDG_EnableWriteAccess(IWDG_TypeDef *iwdg) {
	iwdg->KR = SimKeyEnableAccess;
	simKeyWrites.push_back(SimKeyEnableAccess);
}


inline void LL_IWDG_SetPrescaler(IWDG_TypeDef *iwdg, uint32 prescaler) {
	iwdg->PR = prescaler;
}


inline void LL_IWDG_SetReloadCounter(IWDG_TypeDef *iwdg, uint32 reload) {
	iwdg->RLR = reload;
}


// The number of flag reads after which the update flags clear. Zero keeps the flags as the test set them. The read that counts it down
// to zero clears SR, so a test can make a slow LSI visible: the flags clear after that many milliseconds of simulated time.
inline uint32 simReadsUntilFlagsClear = 0;


// The flags are PVU, RVU and WVU as the vendor reads them (stm32g4xx_ll_iwdg.h:311-313). Each read lets 1 ms of simulated time pass,
// so a wait on a flag that stays set ends by its timeout.
inline uint32 LL_IWDG_IsReady(IWDG_TypeDef *iwdg) {
	SimStepTick();
	if (simReadsUntilFlagsClear > 0) {
		simReadsUntilFlagsClear--;
		if (simReadsUntilFlagsClear == 0) {
			iwdg->SR = 0U;
		}
	}

	return (iwdg->SR & 0x00000007U) == 0U ? 1U : 0U;
}
