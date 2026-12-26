#include <Application.h>
#include <OS/Mutex.h>
#ifdef CONFIG_VHAL_DEMO_BLE_LOOP
	#include <DemoBleLoop/DemoBleLoop.h>
#endif


namespace {


#ifdef CONFIG_VHAL_DEMO_BLE_LOOP
// The BLE loop check replaces the thread demo when CONFIG_VHAL_DEMO_BLE_LOOP is set (see Kconfig).
DemoBleLoop::BleLoopThread bleLoop;
#else
// The console has no lock of its own, and each << is a separate write. Without this mutex, thread A, which has the higher priority, can
// print its whole line in the middle of thread B's.
OS::Mutex consoleMutex;


// Prints its label and a counter to the console, then sleeps for its period. Each thread is its own object, because a ThreadStatic
// runs its Execute once per object.
class CounterThread: public OS::ThreadStatic<1024> {
public:
	const char* label;
	std::chrono::milliseconds period;

public:
	CounterThread(const char* threadLabel, std::chrono::milliseconds threadPeriod):
		label(threadLabel),
		period(threadPeriod) {
	}

	void Execute() override {
		uint32 count = 0U;
		while (true) {
			++count;
			consoleMutex.Lock(OS::Mutex::waitForEver);
			System::console << label << " " << count << Console::endl;
			consoleMutex.UnLock();
			OS::Rtos::Sleep(period);
		}
	}
};


// Thread A prints every 500 ms at normal priority, and thread B every 1000 ms at belowNormal priority.
CounterThread threadA("thread A", 500ms);
CounterThread threadB("thread B", 1000ms);
#endif


}


void Application::Init() {
#ifdef CONFIG_VHAL_DEMO_BLE_LOOP
	OS::Rtos::CreateThread(bleLoop, OS::ThreadPriority::normal, "bleloop");
#else
	OS::Rtos::CreateThread(threadA, OS::ThreadPriority::normal, "thread A");
	OS::Rtos::CreateThread(threadB, OS::ThreadPriority::belowNormal, "thread B");
#endif
}
