#pragma once
// Register model of the independent watchdog (IWDG) for the host tests, shared by the STM32 F1 and F4. It has the register
// layout of RM0008 section 19.4 and the LL functions that IWDGAdapterIwdg.h reaches, and nothing else. Each write to the key
// register is recorded in simKeyWrites, so a test can check the order of the start, reload and write-access keys. The status
// register is always ready unless a test sets its update flags.
#include <System/System.h>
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


inline uint32 LL_IWDG_IsReady(IWDG_TypeDef *iwdg) {
	return (iwdg->SR & 0x00000003U) == 0U ? 1U : 0U;
}
