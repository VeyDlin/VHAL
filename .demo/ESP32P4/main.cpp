#include <Application.h>
#ifdef CONFIG_VHAL_DEMO_USB_NETWORK
	#include <UsbNetwork/DemoUsbNetwork.h>
#endif


extern "C" void app_main() {
	Bsp::Init();
#ifdef CONFIG_VHAL_DEMO_USB_NETWORK
	// The network demo's threads are created here, and Run() returns, since ESP-IDF's scheduler has started already. app_main() ends with it,
	// and the threads go on.
	DemoUsbNetwork::Run();
#else
	Application::Init();
#endif
}
