// The baseline of the client rows: the fake transport and the clock, with no MQTT. The program opens the fake, writes a few bytes, reads
// what the fake gives, and closes it, so the rows of the client read as their difference from this program.
#include "SizeWire.h"
#include <array>


SizeTransport sizeTransport;


void SizeRun() {
	std::array<uint8, 16> buffer{};
	SizeSink(static_cast<uint32>(sizeTransport.Open("broker", 1883U)));
	for (uint32 pass = 0U; pass < 4U; pass++) {
		SizeSink(static_cast<uint32>(sizeTransport.Write(buffer, SizeClock())));
		Result<uint32> received = sizeTransport.Read(buffer, SizeClock());
		SizeSink(received.IsOk() ? received.Value() : 0U);
	}

	SizeSink(sizeTransport.IsOpen() ? 1U : 0U);
	SizeSink(static_cast<uint32>(sizeTransport.Close()));
}
