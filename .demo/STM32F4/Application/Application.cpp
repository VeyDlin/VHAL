#include <Application.h>
#include <DemoUsbCdc/DemoUsbCdc.h>
#ifdef VHAL_DEMO_VUB_PSRAM
#include <DemoVubPsram/DemoVubPsram.h>
#endif
#ifdef VHAL_DEMO_USB_NETWORK
#include <DemoUsbNetwork/DemoUsbNetwork.h>
#endif


void Application::Init() {
	ResultStatus status = Bsp::GetInitStatus();
	if (status != ResultStatus::ok) {
		// A clock did not start. BSP::failedStep names the step for SWD, and the board does not run the demo.
		while (true) {}
	}

#if defined(VHAL_DEMO_USB_NETWORK)
	DemoUsbNetwork::Run();
#elif defined(VHAL_DEMO_VUB_PSRAM)
	DemoVubPsram::Run();
#else
	DemoUsbCdc::Run();
#endif
}
