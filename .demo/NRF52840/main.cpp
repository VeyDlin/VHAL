#include <BSP.h>
#include <DemoNor/DemoNor.h>


int main(void) {
	ResultStatus status = BSP::Init();
	if (status != ResultStatus::ok) {
		// The clock did not start. The board stays here, so the RTT channel shows nothing and the fault is a stop in the debugger.
		while (true) {}
	}

	DemoNor::Run();

	// The test has ended. The board idles, and the RTT channel keeps its last text for the host to read.
	while (true) {
		__WFI();
	}

	return 0;
}
