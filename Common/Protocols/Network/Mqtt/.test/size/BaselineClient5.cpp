// The baseline of the MQTT 5.0 client rows: the fake transport and the clock, with no MQTT. It is the same program as BaselineClient.cpp, so the 5.0
// rows read as their difference from it, as the 3.1.1 rows do.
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
