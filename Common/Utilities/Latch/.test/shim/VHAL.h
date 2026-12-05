#pragma once
// Desktop stand-in for the VHAL umbrella header, for the Latch host tests. The System declaration is kept, so the shared headers
// compile unchanged. A critical section protects nothing on the PC, but the shim keeps the depth and counts the enters, so a test
// can check the sections a call takes.
#include <System/System.h>
#include <cstdint>


// The number of critical sections open now, and the number of enters since the start of the case.
inline int simCriticalDepth = 0;
inline int simCriticalEnters = 0;


inline void System::CriticalSection(bool isEnable) {
	if (isEnable) {
		simCriticalDepth++;
		simCriticalEnters++;
	} else {
		simCriticalDepth--;
	}
}
