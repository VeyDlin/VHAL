#include <BSP.h>
#include <DemoUartConsole/DemoUartConsole.h>


int main(void) {
	ResultStatus status = BSP::Initialization();
	if (status != ResultStatus::ok) {
		// The clock or the console did not start. BSP::failedStep names the step for SWD, and the board does not run the demo.
		while (true) {}
	}

	DemoUartConsole::Run();
	return 0;
}
