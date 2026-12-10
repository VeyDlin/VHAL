#include "ProbeSocket.h"
#include <Protocols/Network/WebSocket/WebSocketClient.h>


// The client with its handshake, frames, fragmentation and close path, as one connect and one exchange.
void ProbeClient(SocketAdapter& socket, Memory::IAllocator& memory) {
	WebSocketClient client(socket, memory);
	client.Connect("ws://example.test/", WebSocketClient::ConnectOptions{});
	client.SendText("probe");
	client.Poll(0);
	client.Close();
}
