#include <Application.h>
#include <AppThreads/MainTask.h>
#include <AppThreads/McuWatchDogTask.h>
#ifdef CONFIG_VHAL_DEMO_WEBSOCKET_SERVER
	#include <AppThreads/WebSocketServerTask.h>
#endif
#ifdef CONFIG_VHAL_DEMO_PARTITION_STORE
	#include <AppThreads/PartitionStoreTask.h>
#endif
#ifdef CONFIG_VHAL_DEMO_LED_STRIP
	#include <AppThreads/LedStripTask.h>
#endif
#ifdef CONFIG_VHAL_DEMO_NETWORK_LOOP
	#include <AppThreads/NetworkLoopTask.h>
#endif
#ifdef CONFIG_VHAL_DEMO_BLE_LOOP
	#include <AppThreads/BleLoopTask.h>
#endif


MainTask Application::main;
McuWatchDogTask Application::mcuWatchDog;
#ifdef CONFIG_VHAL_DEMO_WEBSOCKET_SERVER
	WebSocketServerTask Application::webSocketServer;
#endif
#ifdef CONFIG_VHAL_DEMO_PARTITION_STORE
	PartitionStoreTask Application::partitionStore;
#endif
#ifdef CONFIG_VHAL_DEMO_LED_STRIP
	LedStripTask Application::ledStrip;
#endif
#ifdef CONFIG_VHAL_DEMO_NETWORK_LOOP
	NetworkLoopTask Application::networkLoop;
#endif
#ifdef CONFIG_VHAL_DEMO_BLE_LOOP
	BleLoopTask Application::bleLoop;
#endif


void Application::Init() {
	InitSystemHandle();

	// The demo choice: the WebSocket server replaces the blink task when VHAL_DEMO_WEBSOCKET_SERVER is set, and the partition store
	// replaces it when VHAL_DEMO_PARTITION_STORE is set, and the LED strip replaces it when VHAL_DEMO_LED_STRIP is set. The options exclude
	// each other in Kconfig.
#if defined(CONFIG_VHAL_DEMO_WEBSOCKET_SERVER)
	Rtos::CreateThread(webSocketServer, ThreadPriority::normal, "wsserver");
#elif defined(CONFIG_VHAL_DEMO_PARTITION_STORE)
	Rtos::CreateThread(partitionStore, ThreadPriority::normal, "partition");
#elif defined(CONFIG_VHAL_DEMO_LED_STRIP)
	Rtos::CreateThread(ledStrip, ThreadPriority::normal, "ledstrip");
#elif defined(CONFIG_VHAL_DEMO_NETWORK_LOOP)
	Rtos::CreateThread(networkLoop, ThreadPriority::normal, "netloop");
#elif defined(CONFIG_VHAL_DEMO_BLE_LOOP)
	Rtos::CreateThread(bleLoop, ThreadPriority::normal, "bleloop");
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
