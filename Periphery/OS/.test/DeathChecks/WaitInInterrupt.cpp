// expect: an event wait in an interrupt, which must not wait
#include <Utilities/DataTypes.h>
#include <OS/Event.h>


// An event wait in an interrupt is refused: the port prints its message and aborts the program. The program must not return.
int main() {
	OS::Event event(100ms, 0b1U);
	OS::RtosWrapper::RunAsInterrupt([&event]() {
		(void)event.Wait();
	});
	return 0;
}
