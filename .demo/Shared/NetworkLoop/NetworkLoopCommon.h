#pragma once
// What every case of the network loop self-test uses: the console, the verdicts, the byte patterns and the spin. Only the tester thread writes to
// the console, so the lines of the cases do not mix.
#include <NetworkLoopBoard.h>
#include <System/System.h>
#include <Utilities/Console/Console.h>
#include <Utilities/DataTypes.h>


namespace NetworkLoop {


// The console of the self-test.
inline Console& Out() {
	return System::console;
}


// Ends a case with the line PASS name, and counts it in the round.
void Pass(const char* name);


// Ends a case with the line FAIL name: reason, and counts it in the round.
void Fail(const char* name, const char* reason);


// The byte at index of a stream. The value depends on the stream's seed and on the index, so a byte in the wrong place, or a stream that got
// another stream's bytes, shows as a mismatch.
inline uint8 PatternByte(uint32 seed, uint32 index) {
	return static_cast<uint8>(index * 31U + seed * 7U + (index >> 8U));
}


// Holds the calling thread for the given microseconds, by a spin. A sleep lasts longer than a hold of 100 microseconds, so the gate cases spin.
inline void SpinFor(int64 microseconds) {
	int64 until = NetworkLoopBoard::NowUs() + microseconds;
	while (NetworkLoopBoard::NowUs() < until) {
	}
}


}
