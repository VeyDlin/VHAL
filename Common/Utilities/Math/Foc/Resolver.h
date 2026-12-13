#pragma once
#include <VHAL.h>


class Resolver {
private:
	struct {
		int32 rawTheta = 0; // Raw position data from resolver
	} in;


public:
	struct {
		uint16 stepsPerTurn = 0;   // Number of discrete positions
		uint32 mechScaler = 0;     // turns per count in Q30: 0.9999 / total count * 2^30 (the 0.9999 is a margin the user sets)
		uint16 polePairs = 2;      // Number of pole pairs
		int32 initTheta = 0;       // Raw angular offset between encoder index and phase a
	} parameters;

	struct Out {
		int32 elecTheta = 0; // Motor Electrical angle (Q24)
		int32 mechTheta = 0; // Motor Mechanical Angle (Q24)
	} out;


	Resolver& Set(int32 rawTheta) {
		in.rawTheta = rawTheta;
		return *this;
	}


	Resolver& Resolve() {
		// The offset-corrected count is a Q0 integer, held in 64 bits, so a count of any 32-bit value keeps its low bits.
		// mechScaler is Q30 turns per count, so the product is Q30 turns (Q30 * Q0). Shifting right by 15 gives Q15 turns,
		// and masking with 0x7FFF wraps one turn (2^15 units), which is exact for negative products too (two's complement).
		int64 offsetCount = static_cast<int64>(in.rawTheta) - static_cast<int64>(parameters.initTheta);
		int64 turnsQ15 = ((static_cast<int64>(parameters.mechScaler) * offsetCount) >> 15) & 0x7FFF;

		// Q15 -> Q24 is a shift by 9 (2^9 units of Q24 per unit of Q15). The mechanical angle is in Q24 turns.
		out.mechTheta = static_cast<int32>(turnsQ15 << 9);

		// Electrical angle in Q24: pole pairs (Q0) times the mechanical angle (Q24), wrapped to one turn (2^24 units).
		int64 elecQ24 = (static_cast<int64>(parameters.polePairs) * out.mechTheta) & 0x00FFFFFF;
		out.elecTheta = static_cast<int32>(elecQ24);

		return *this;
	}


	Out Get() {
		return out;
	}
};
