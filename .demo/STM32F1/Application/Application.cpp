#include <Application.h>
#include <DemoUartConsole/DemoUartConsole.h>


void Application::Init() {
	ResultStatus status = Bsp::GetInitStatus();
	if (status != ResultStatus::ok) {
		// The clock or the console did not start. BSP::failedStep names the step for SWD, and the board does not run the demo.
		while (true) {}
	}

	DemoUartConsole::Run();
}
