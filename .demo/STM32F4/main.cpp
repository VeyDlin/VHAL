#include <BSP.h>
#include <DemoUSBCdc/DemoUSBCdc.h>


int main(void) {
	ResultStatus status = BSP::Init();
	if (status != ResultStatus::ok) {
		// A clock did not start. BSP::failedStep names the step for SWD, and the board does not run the demo.
		while (true) {}
	}

	DemoUSBCdc::Run();
	return 0;
}
