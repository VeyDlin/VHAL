#include <DemoNetworkLoop/DemoNetworkLoop.h>
#include <Bsp.h>
#include <NetworkLoop.h>
#include <NetworkLoopBoard.h>
#include <esp_random.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>


namespace DemoNetworkLoop {


void Run(const OS::IThread& self) {
	// The console goes to UART0, as in the other demos.
	Bsp::consoleSerial.SetParameters({
		.baudRate = 115200
	});
	System::SetWriteHandler([](const char* text, size_t length) {
		Bsp::consoleSerial.WriteArray(reinterpret_cast<const uint8*>(text), static_cast<uint32>(length));
	});
	NetworkLoop::Run(self);
}


}


namespace NetworkLoopBoard {


uint32 NowMs() {
	return System::GetTick32();
}


int64 NowUs() {
	return esp_timer_get_time();
}


uint32 RandomWord() {
	return esp_random();
}


uint32 FreeHeapBytes() {
	return static_cast<uint32>(esp_get_free_heap_size());
}


void SetCoreAffinity(const char* threadName, uint32 coreMask) {
#if defined(configUSE_CORE_AFFINITY) && (configUSE_CORE_AFFINITY == 1)
	TaskHandle_t handle = xTaskGetHandle(threadName);
	if (handle != nullptr) {
		vTaskCoreAffinitySet(handle, static_cast<UBaseType_t>(coreMask));
	}
#else
	// The kernel of ESP-IDF pins a task only when it is created. Its scheduler puts two busy threads on the two cores by itself.
	static_cast<void>(threadName);
	static_cast<void>(coreMask);
#endif
}


}
