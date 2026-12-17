#include <Application.h>


namespace {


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
			System::console << label << " " << count << Console::endl;
			OS::Rtos::Sleep(period);
		}
	}
};


// Thread A prints every 500 ms at normal priority, and thread B every 1000 ms at belowNormal priority.
CounterThread threadA("thread A", std::chrono::milliseconds(500));
CounterThread threadB("thread B", std::chrono::milliseconds(1000));


}


void Application::Init() {
	OS::Rtos::CreateThread(threadA, OS::ThreadPriority::normal, "thread A");
	OS::Rtos::CreateThread(threadB, OS::ThreadPriority::belowNormal, "thread B");
}
