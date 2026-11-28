#include "FOCCheck.h"
#include <Utilities/Math/FOC/Resolver.h>
#include <cstdint>


// Host checks for Resolver. The reference is the arithmetic of Resolve in 64-bit integers, written out in the test: the
// offset-corrected count times the scale, shifted by one, wrapped to 15 bits, shifted to Q24; the electrical angle multiplies
// by the pole pairs and wraps to 24 bits. The bound is zero: integer arithmetic must agree exactly. The counts cover values
// above 32767, which the 16-bit truncation of the count used to wrap, and values up to 2^30.


namespace {

struct Expected {
	int32 mech = 0;
	int32 elec = 0;
};


Expected Reference(int64 count, int64 scaler, int64 polePairs, int64 initTheta) {
	int64 offset = count - initTheta;
	int64 scaled = (scaler * offset) >> 1;
	int64 mech = (scaled & 0x7FFF) << 9;
	int64 elec = (polePairs * mech) & 0xFFFFFF;

	return Expected{static_cast<int32>(mech), static_cast<int32>(elec)};
}


// Counts the mismatches between the block and the reference over a range of counts, for one resolver setup.
void Sweep(const char* name, Resolver& resolver, int64 first, int64 last, int64 step) {
	int64 scaler = static_cast<int64>(resolver.parameters.mechScaler);
	int64 polePairs = static_cast<int64>(resolver.parameters.polePairs);
	int64 initTheta = static_cast<int64>(resolver.parameters.initTheta);
	double mismatches = 0;

	for (int64 count = first; count <= last; count += step) {
		resolver.Set(static_cast<int32>(count)).Resolve();
		Resolver::Out out = resolver.Get();
		Expected expected = Reference(count, scaler, polePairs, initTheta);

		if (out.mechTheta != expected.mech || out.elecTheta != expected.elec) {
			mismatches++;
		}
	}

	FOCCheck::Report(name, mismatches, 0.0, __LINE__);
}

}


int main() {
	// 4096 counts per turn scaled to 0.9999 of a turn, with 4 pole pairs and an offset of 1234 counts
	Resolver resolver;
	resolver.parameters.stepsPerTurn = 4096;
	resolver.parameters.mechScaler = static_cast<uint32>(0.9999 * 1073741824.0 / 4096.0);
	resolver.parameters.polePairs = 4;
	resolver.parameters.initTheta = 1234;

	Sweep("Resolver counts -70000 to 70000", resolver, -70000, 70000, 37);
	Sweep("Resolver counts 32760 to 32780 (around the 16-bit limit)", resolver, 32760, 32780, 1);
	Sweep("Resolver counts 65500 to 65600 (second 16-bit wrap)", resolver, 65500, 65600, 1);
	Sweep("Resolver counts 2^30 - 2^20 to 2^30 + 2^20", resolver, (int64(1) << 30) - (int64(1) << 20), (int64(1) << 30) + (int64(1) << 20), 997);

	return FOCCheck::Finish();
}
