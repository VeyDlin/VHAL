#pragma once
#include <System/System.h>
#include <cstdio>
#include <cstdlib>


// Counts the failed checks of a test. main returns the count's result, so a failing check fails its test.
inline int simFailures = 0;


// The critical sections of a test: the number open now, and every enter since the start. A host has no interrupts, so a section
// protects nothing here; the counts let a test see the sections a call takes.
inline int simCriticalDepth = 0;

inline uint32 simCriticalEnters = 0;


inline void System::CriticalSection(bool isEnable) {
	if (isEnable) {
		simCriticalDepth++;
		simCriticalEnters++;
		return;
	}

	if (simCriticalDepth == 0) {
		std::abort();
	}

	simCriticalDepth--;
}


inline void SimExpectAt(bool condition, const char* text, int line) {
	if (!condition) {
		std::fprintf(stderr, "check failed at line %d: %s\n", line, text);
		simFailures++;
	}
}


#define SimCheck(condition) SimExpectAt((condition), #condition, __LINE__)
