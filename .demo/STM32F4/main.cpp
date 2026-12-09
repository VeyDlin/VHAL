#include <BSP.h>
#include <DemoUSBCdc/DemoUSBCdc.h>
#ifdef VHAL_DEMO_VUB_PSRAM
#include <DemoVubPsram/DemoVubPsram.h>
#endif


int main(void) {
	ResultStatus status = BSP::Init();
	if (status != ResultStatus::ok) {
		// A clock did not start. BSP::failedStep names the step for SWD, and the board does not run the demo.
		while (true) {}
	}

#ifdef VHAL_DEMO_VUB_PSRAM
	DemoVubPsram::Run();
#else
	DemoUSBCdc::Run();
#endif
	return 0;
}
