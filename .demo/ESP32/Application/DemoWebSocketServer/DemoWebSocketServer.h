#pragma once
#include <Bsp.h>


namespace DemoWebSocketServer {
	// Starts the Wi-Fi access point (WPA2, SSID and password from the VHAL_DEMO_WIFI options), the HTTP server on port 80 with GET /hello,
	// and the WebSocket route /ws. It serves them in a loop and does not return, so it runs on its own task. The caller has run Bsp::Init().
	void Run();
}
