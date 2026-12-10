#include "ProbeSocket.h"
#include <Protocols/Network/WebSocket/WebSocketConnection.h>


// The server connection with a 1 KiB message bound: the reads, the message pieces, the control frames and the sends.
void ProbeConnection(Callback::Function<uint32()> clock, const uint8* data, uint32 size) {
	WebSocketConnection<1024> connection(probeSocket, clock, 5000, 1000);
	connection.onMessage = [](std::span<const uint8> piece, bool text, bool first, bool last) {
		(void)piece;
		(void)text;
		(void)first;
		(void)last;
	};
	connection.Process();
	connection.SendText("probe");
	connection.SendBinary(std::span<const uint8>(data, size));
	connection.SendPing(std::span<const uint8>(data, size > 125 ? 125 : size));
	connection.Close(1000);
}
