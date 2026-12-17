#pragma once
#include <Application.h>
#include <DemoWebSocketServer/DemoWebSocketServer.h>


// The WebSocket server demo's task. ESP-IDF counts the task stack in bytes. The server's objects are static, so the stack holds only the frames.
class WebSocketServerTask : public ThreadStatic<8192> {
public:
	void Execute() override {
		DemoWebSocketServer::Run();
	}
};
