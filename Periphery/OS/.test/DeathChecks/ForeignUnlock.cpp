// expect: an unlock of a mutex by a thread that does not own it
#include <Utilities/DataTypes.h>
#include <OS/Mutex.h>
#include <OS/Rtos.h>


namespace {


// Unlocks the mutex that the main thread holds. The port prints its message and aborts the program.
class Unlocker: public OS::ThreadStatic<512> {
public:
	OS::Mutex* target = nullptr;

	void Execute() override {
		target->UnLock();
	}
};


OS::Mutex mutex;
Unlocker unlocker;


}


// The main thread holds the mutex, and a thread of its own unlocks it. The main thread waits for the abort, and must not return.
int main() {
	mutex.Lock(OS::Mutex::waitForEver);
	unlocker.target = &mutex;
	OS::Rtos::CreateThread(unlocker, OS::ThreadPriority::normal, "unlocker");
	OS::Rtos::Sleep(2000ms);
	return 0;
}
