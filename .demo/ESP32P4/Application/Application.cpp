#include <Application.h>
#include <AppThreads/MainTask.h>


MainTask Application::main;


void Application::Init() {
	InitSystemHandle();

	RTOS::CreateThread(main, ThreadPriority::normal, "main");

	// ESP-IDF starts the scheduler before app_main(), so there is no RTOS::Start() here.
}


void Application::InitSystemHandle() {
	// System::DelayMs() already sleeps through the RTOS: the ESP32 port sets rtosDelayMsHandle in System::Init().

	// For log System::CriticalError()
	System::criticalErrorHandle = [](auto message, auto file, auto line) {
		// Save to FLASH or/and log
	};
}
