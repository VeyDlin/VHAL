#pragma once
#include <Bsp.h>


namespace DemoWebSocketClient {
	// Joins the access point of the ESP32 WebSocket server demo, runs the HTTP and WebSocket clients against it and prints one PASS or FAIL line
	// per check, then SUMMARY. It runs once and returns, on its own task. The caller has run Bsp::Init().
	void Run();
}
