#include "ProbeSocket.h"
#include <Protocols/Network/WebSocket/WebSocketHandshake.h>


// The server's handshake answer: the checks, the accept key and the 101 or refusal write.
ResultStatus ProbeHandshake(const WebSocketHandshake::Request& request, std::span<const std::string_view> protocols) {
	std::string_view selected;
	return WebSocketHandshake::Answer(probeSocket, request, protocols, selected);
}
