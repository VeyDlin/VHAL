#include <Application.h>
#include <AppThreads/MainTask.h>
#include <AppThreads/McuWatchDogTask.h>
#ifdef CONFIG_VHAL_DEMO_WEBSOCKET_SERVER
	#include <AppThreads/WebSocketServerTask.h>
#endif


MainTask Application::main;
McuWatchDogTask Application::mcuWatchDog;
#ifdef CONFIG_VHAL_DEMO_WEBSOCKET_SERVER
	WebSocketServerTask Application::webSocketServer;
#endif


void Application::Init() {
	InitSystemHandle();

	// The demo choice: the WebSocket server replaces the blink task when VHAL_DEMO_WEBSOCKET_SERVER is set.
#ifdef CONFIG_VHAL_DEMO_WEBSOCKET_SERVER
	Rtos::CreateThread(webSocketServer, ThreadPriority::normal, "wsserver");
#else
	Rtos::CreateThread(main, ThreadPriority::normal, "main");
#endif

	if (useWatchDog) {
		Rtos::CreateThread(mcuWatchDog, ThreadPriority::realtime, "watchdog");
	}

	// ESP-IDF starts the scheduler before app_main(), so there is no RTOS::Start() here.
}


void Application::InitSystemHandle() {
	// System::DelayMs() already sleeps through the RTOS: the ESP32 port sets rtosDelayMsHandle in System::Init().

	// For log System::CriticalError()
	System::criticalErrorHandle = [](auto message, auto file, auto line) {
		// Save to FLASH or/and log
	};
}
