// expect: a second lock of a mutex by its owner, with no time-out
#include <Utilities/DataTypes.h>
#include <OS/Mutex.h>


// The owner locks the mutex again with no time-out. Nothing can release it before this call returns, so the port prints its message and
// aborts. The program must not return.
int main() {
	OS::Mutex mutex;
	mutex.Lock(OS::Mutex::waitForEver);
	mutex.Lock(OS::Mutex::waitForEver);
	return 0;
}
