#include "FOCCheck.h"
#include <Utilities/Math/FOC/Resolver.h>
#include <algorithm>
#include <cstdint>


// Host checks for Resolver, which turns a count of the encoder into Q24 turns. The scale is set so that one count is 1 / steps of
// a turn: mechScaler = 2^30 / steps (Q30), which is exact for 4096 steps. The expected output of a count c with offset o is
// ((c - o) mod steps) / steps * 2^24 in Q24, and the electrical angle is pole pairs times it, wrapped to one turn. The bound is
// one LSB of the output type (Q24), which is the requirement. The count is zero: the arithmetic is exact in integers, and the mechanical
// scale is 2^30 / steps, exact for power-of-two steps. The bound is the requirement, not a count. The counts cover a quarter, a half and a full
// turn, and counts above 32767 (9 turns and a quarter, 10 turns and a half), where the old 16-bit cast wrapped.


namespace {

constexpr int64 steps = 4096;
constexpr int64 turn = 1 << 24;      // one turn in Q24


// The expected mechanical and electrical outputs in Q24 for one count.
void Expected(int64 count, int64 offset, int64 polePairs, int64& mech, int64& elec) {
	int64 turns = ((count - offset) % steps + steps) % steps;
	mech = turns * (turn / steps);
	elec = (polePairs * mech) % turn;
}


// Largest error in LSB of the output over a set of counts, for one resolver setup. The errors of the mechanical and electrical
// angle are both measured.
void Sweep(const char* name, Resolver& resolver, int64 first, int64 last, int64 step) {
	int64 offset = static_cast<int64>(resolver.parameters.initTheta);
	int64 polePairs = static_cast<int64>(resolver.parameters.polePairs);
	int64 worst = 0;

	for (int64 count = first; count <= last; count += step) {
		resolver.Set(static_cast<int32>(count)).Resolve();
		Resolver::Out out = resolver.Get();
		int64 mech = 0;
		int64 elec = 0;
		Expected(count, offset, polePairs, mech, elec);

		int64 errorMech = static_cast<int64>(out.mechTheta) - mech;
		int64 errorElec = static_cast<int64>(out.elecTheta) - elec;
		int64 magnitude = std::max(errorMech < 0 ? -errorMech : errorMech, errorElec < 0 ? -errorElec : errorElec);
		worst = std::max(worst, magnitude);
	}

	FOCCheck::Report(name, static_cast<double>(worst), 1.0, __LINE__);
}

}


int main() {
	// 4096 steps per turn, exact scale, 4 pole pairs (the electrical angle is 4 turns per mechanical turn)
	Resolver resolver;
	resolver.parameters.stepsPerTurn = 4096;
	resolver.parameters.mechScaler = static_cast<uint32>((1ull << 30) / steps);
	resolver.parameters.polePairs = 4;
	resolver.parameters.initTheta = 0;

	Sweep("Resolver quarter, half and full turn at 4096 steps (counts 1024, 2048, 4096)", resolver, 1024, 4096, 1024);
	Sweep("Resolver counts above 32767 (37888 and 43008, a quarter and a half turn)", resolver, 37888, 43008, 5120);
	Sweep("Resolver counts 0 to 4095 (every count)", resolver, 0, 4095, 1);
	Sweep("Resolver counts -8192 to -4097 (negative counts wrap to a turn)", resolver, -8192, -4097, 1);

	// The offset is subtracted before the scale: a count equal to the offset is zero.
	resolver.parameters.initTheta = 1234;
	Sweep("Resolver with offset 1234, counts 1234 to 1234 + 4096 (every count)", resolver, 1234, 1234 + 4095, 1);
	Sweep("Resolver with offset 1234, counts 37888 + 1234 (quarter turn above 32767)", resolver, 37888 + 1234, 37888 + 1234, 1);

	return FOCCheck::Finish();
}
