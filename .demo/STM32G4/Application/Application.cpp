#include <Application.h>
// CMake defines VHAL_DEMO_<name> for the demo chosen with VHAL_DEMO. A demo folder needs its branch here, or the build stops.
#if defined(VHAL_DEMO_UsbBench)
#include <DemoUsbBench/DemoUsbBench.h>
#elif defined(VHAL_DEMO_UsbComposite)
#include <DemoUsbComposite/DemoUsbComposite.h>
#elif defined(VHAL_DEMO_UsbStorage)
#include <DemoUsbStorage/DemoUsbStorage.h>
#elif defined(VHAL_DEMO_UsbDfu)
#include <DemoUsbDfu/DemoUsbDfu.h>
#elif defined(VHAL_DEMO_UsbNetwork)
#include <DemoUsbNetwork/DemoUsbNetwork.h>
#elif defined(VHAL_DEMO_UsbAudio)
#include <DemoUsbAudio/DemoUsbAudio.h>
#elif defined(VHAL_DEMO_Regex)
#include <DemoRegex/DemoRegex.h>
#elif defined(VHAL_DEMO_Modbus)
#include <DemoModbus/DemoModbus.h>
#elif defined(VHAL_DEMO_Vub)
#include <DemoVub/DemoVub.h>
#else
#error "No demo is selected: set VHAL_DEMO to a demo folder under Application/, and add its branch to Application/Application.cpp"
#endif


void Application::Init() {
	ResultStatus consoleStatus = Bsp::GetInitStatus();
#if defined(VHAL_DEMO_UsbBench)
	DemoUsbBench::Run(consoleStatus);
#elif defined(VHAL_DEMO_UsbComposite)
	DemoUsbComposite::Run(consoleStatus);
#elif defined(VHAL_DEMO_UsbStorage)
	DemoUsbStorage::Run(consoleStatus);
#elif defined(VHAL_DEMO_UsbDfu)
	DemoUsbDfu::Run(consoleStatus);
#elif defined(VHAL_DEMO_UsbNetwork)
	DemoUsbNetwork::Run(consoleStatus);
#elif defined(VHAL_DEMO_UsbAudio)
	DemoUsbAudio::Run(consoleStatus);
#elif defined(VHAL_DEMO_Regex)
	DemoRegex::Run(consoleStatus);
#elif defined(VHAL_DEMO_Modbus)
	DemoModbus::Run(consoleStatus);
#elif defined(VHAL_DEMO_Vub)
	DemoVub::Run(consoleStatus);
#endif
}
