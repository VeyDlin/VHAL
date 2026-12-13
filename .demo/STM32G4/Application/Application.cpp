#include <Application.h>
// CMake defines VHAL_DEMO_<name> for the demo chosen with VHAL_DEMO. A demo folder needs its branch here, or the build stops.
#if defined(VHAL_DEMO_USBBench)
#include <DemoUsbBench/DemoUsbBench.h>
#elif defined(VHAL_DEMO_USBComposite)
#include <DemoUsbComposite/DemoUsbComposite.h>
#elif defined(VHAL_DEMO_USBStorage)
#include <DemoUsbStorage/DemoUsbStorage.h>
#elif defined(VHAL_DEMO_USBDfu)
#include <DemoUsbDfu/DemoUsbDfu.h>
#elif defined(VHAL_DEMO_USBNetwork)
#include <DemoUsbNetwork/DemoUsbNetwork.h>
#elif defined(VHAL_DEMO_USBAudio)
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


void Application::Run(ResultStatus consoleStatus) {
#if defined(VHAL_DEMO_USBBench)
	DemoUsbBench::Run(consoleStatus);
#elif defined(VHAL_DEMO_USBComposite)
	DemoUsbComposite::Run(consoleStatus);
#elif defined(VHAL_DEMO_USBStorage)
	DemoUsbStorage::Run(consoleStatus);
#elif defined(VHAL_DEMO_USBDfu)
	DemoUsbDfu::Run(consoleStatus);
#elif defined(VHAL_DEMO_USBNetwork)
	DemoUsbNetwork::Run(consoleStatus);
#elif defined(VHAL_DEMO_USBAudio)
	DemoUsbAudio::Run(consoleStatus);
#elif defined(VHAL_DEMO_Regex)
	DemoRegex::Run(consoleStatus);
#elif defined(VHAL_DEMO_Modbus)
	DemoModbus::Run(consoleStatus);
#elif defined(VHAL_DEMO_Vub)
	DemoVub::Run(consoleStatus);
#endif
}
