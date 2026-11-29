#include <VHAL.h>
#include <Core/DebugPort.h>
#include <bit>
#include <cinttypes>
#include <cstdio>
#include <string>


namespace {


// The data line. In output mode the driver's levels are recorded in the order they are driven. In input mode the first read is
// high and the others are low: that is the ACK OK of a command (bits 2 to 0 are 1, 0, 0), and the data and parity reads after it
// are zero, so every read checks out.
class RecordingDataPin : public AGPIO {
private:
	bool outputMode = false;
	int readsInInput = 0;

public:
	std::string driven;


	AGPIO& SetParameters(Parameters parameters) override {
		outputMode = parameters.mode == Mode::Output;
		readsInInput = 0;
		return *this;
	}


	AGPIO& SetState(bool state) override {
		if (outputMode) {
			driven += state ? '1' : '0';
		}
		return *this;
	}


	bool GetState() override {
		readsInInput++;
		return readsInInput == 1;
	}
};


// The clock line. Its levels are not checked.
class IdleClockPin : public AGPIO {
public:
	AGPIO& SetParameters(Parameters parameters) override {
		(void)parameters;
		return *this;
	}


	AGPIO& SetState(bool state) override {
		(void)state;
		return *this;
	}


	bool GetState() override {
		return false;
	}
};


// The write of SELECT for one AP and bank. The frame is 7 command bits (start, APnDP, RnW, two address bits, parity, stop), then
// the 32 data bits from the least significant bit, then the parity bit and the turnaround bit.
int CheckSelectWrite(unsigned int apSel, unsigned int apBank, uint32 expected) {
	RecordingDataPin dataPin;
	IdleClockPin clockPin;
	DebugPort port(clockPin, dataPin, 1000000);
	port.Init();

	dataPin.driven.clear();
	port.Select(apSel, apBank);

	const std::string &bits = dataPin.driven;
	if (bits.size() != 41) {
		std::fprintf(stderr, "Select(%u, %u): %zu bits driven, expected 41\n", apSel, apBank, bits.size());
		return 1;
	}

	// SELECT is register 2 of the debug port (address bits 0 and 1 for reg 2 are 0 and 1), written with RnW 0 and APnDP 0.
	if (bits.substr(0, 7) != "1000110") {
		std::fprintf(stderr, "Select(%u, %u): command bits are %s, expected 1000110\n", apSel, apBank, bits.substr(0, 7).c_str());
		return 1;
	}

	uint32 written = 0;
	for (unsigned int bit = 0; bit < 32; bit++) {
		if (bits[7 + bit] == '1') {
			written |= (1u << bit);
		}
	}

	int failures = 0;
	if (written != expected) {
		std::fprintf(stderr, "Select(%u, %u) wrote 0x%08" PRIx32 ", expected 0x%08" PRIx32 "\n", apSel, apBank, written, expected);
		failures++;
	}

	bool parityOdd = (std::popcount(expected) & 1) != 0;
	if ((bits[39] == '1') != parityOdd) {
		std::fprintf(stderr, "Select(%u, %u): parity bit does not match 0x%08" PRIx32 "\n", apSel, apBank, expected);
		failures++;
	}

	return failures;
}


}


int main() {
	int failures = 0;

	// The AP number is in bits 31 to 24 and the bank in bits 7 to 4.
	failures += CheckSelectWrite(2, 3, 0x02000030);
	failures += CheckSelectWrite(0x80, 0xf, 0x800000f0);
	failures += CheckSelectWrite(1, 0, 0x01000000);

	if (failures != 0) {
		std::fprintf(stderr, "%d check(s) failed\n", failures);
		return 1;
	}
	return 0;
}
