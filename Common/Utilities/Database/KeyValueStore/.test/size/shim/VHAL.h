#pragma once
// Stand-in for the VHAL umbrella header, for the key-value store size programs only. The real one selects a port, which a probe compile does
// not have. The System declaration is kept, and the clock, the delays and the critical section a program reaches are defined here as
// stubs: a probe measures code, and no program runs its wait loops or takes a section.
#include <System/System.h>


inline uint64 System::GetMs() {
	return 0;
}


inline void System::DelayMs(uint32 delay) {
	(void)delay;
}


inline void System::DelayUs(uint32 delay) {
	(void)delay;
}


inline void System::CriticalSection(bool isEnable) {
	(void)isEnable;
}
