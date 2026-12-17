#pragma once
#include <Application.h>
#include <DemoWebSocketClient/DemoWebSocketClient.h>


// The WebSocket client test's task. ESP-IDF counts the task stack in bytes. The clients' buffers are on the heap, and the stack holds the frames.
class WebSocketClientTask : public ThreadStatic<8192> {
public:
	void Execute() override {
		DemoWebSocketClient::Run();
	}
};
