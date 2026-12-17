#include <Application.h>
#ifdef CONFIG_VHAL_DEMO_WEBSOCKET_CLIENT
	#include <AppThreads/WebSocketClientTask.h>
#else
	#include <AppThreads/MainTask.h>
#endif


// The demo choice: the WebSocket client test replaces the VUB demo when VHAL_DEMO_WEBSOCKET_CLIENT is set. Only the chosen demo is built.
#ifdef CONFIG_VHAL_DEMO_WEBSOCKET_CLIENT
	WebSocketClientTask Application::webSocketClient;
#else
	MainTask Application::main;
#endif


void Application::Init() {
	InitSystemHandle();

#ifdef CONFIG_VHAL_DEMO_WEBSOCKET_CLIENT
	Rtos::CreateThread(webSocketClient, ThreadPriority::normal, "wsclient");
#else
	Rtos::CreateThread(main, ThreadPriority::normal, "main");
#endif

	// ESP-IDF starts the scheduler before app_main(), so there is no RTOS::Start() here.
}


void Application::InitSystemHandle() {
	// System::DelayMs() already sleeps through the RTOS: the ESP32 port sets rtosDelayMsHandle in System::Init().

	// For log System::CriticalError()
	System::criticalErrorHandle = [](auto message, auto file, auto line) {
		// Save to FLASH or/and log
	};
}
