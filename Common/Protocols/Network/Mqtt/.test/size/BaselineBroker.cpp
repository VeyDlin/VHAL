// The baseline of the broker rows: the fake listener, its connection and the clock, with no MQTT. The program accepts a connection, writes and
// reads on it, and closes it and the listener, so the rows of the broker read as their difference from this program.
#include "SizeWire.h"
#include <array>


SizeListener sizeListener;


void SizeRun() {
	std::array<uint8, 16> buffer{};
	for (uint32 pass = 0U; pass < 4U; pass++) {
		Result<SizeConnection> accepted = sizeListener.Accept(SizeClock());
		if (accepted.IsOk()) {
			SizeConnection& connection = accepted.Value();
			SizeSink(static_cast<uint32>(connection.Write(buffer, SizeClock())));
			Result<uint32> received = connection.Read(buffer, SizeClock());
			SizeSink(received.IsOk() ? received.Value() : 0U);
			SizeSink(static_cast<uint32>(connection.Close()));
		}
	}

	SizeSink(static_cast<uint32>(sizeListener.Close()));
}
