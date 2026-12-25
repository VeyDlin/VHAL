#include <Application.h>
#if defined(VHAL_BENCH_USB)
#include <DemoUsbBench/DemoUsbBench.h>
#elif defined(VHAL_RING_STORE)
#include <DemoRingStore/DemoRingStore.h>
#elif defined(VHAL_RING_STORE_DOWNLOAD)
#include <DemoRingStoreDownload/DemoRingStoreDownload.h>
#elif defined(VHAL_USB_NETWORK)
#include <UsbNetwork/DemoUsbNetwork.h>
#elif defined(VHAL_TIMING_TEST)
#include <DemoTimingTest/DemoTimingTest.h>
#elif defined(VHAL_ANALOG_TEST)
#include <DemoAnalogTest/DemoAnalogTest.h>
#elif defined(VHAL_UART_I2C_TEST)
#include <DemoUartI2cTest/DemoUartI2cTest.h>
#elif defined(VHAL_I2C_SLAVE)
#include <DemoI2cSlave/DemoI2cSlave.h>
#else
#include <DemoNor/DemoNor.h>
#endif


void Application::Init() {
	ResultStatus status = Bsp::GetInitStatus();
	if (status != ResultStatus::ok) {
		// The clock did not start. The board stays here, so the RTT channel shows nothing and the fault is a stop in the debugger.
		while (true) {}
	}

#if defined(VHAL_BENCH_USB)
	// The USB bench runs until the board is reset; its main loop sleeps when there is no work.
	DemoUsbBench::Run(status);
#elif defined(VHAL_RING_STORE)
	// The ring store target runs its phases once.
	DemoRingStore::Run();
#elif defined(VHAL_RING_STORE_DOWNLOAD)
	// The ring store download runs until the board is reset.
	DemoRingStoreDownload::Run();
#elif defined(VHAL_USB_NETWORK)
	// The USB adapter is started before the demo, as the download does. The network runs until the board is reset. An adapter that does
	// not start stops the board here, as a clock that does not start does.
	if (Bsp::InitUsb() != ResultStatus::ok) {
		while (true) {}
	}

	DemoUsbNetwork::Run();
#elif defined(VHAL_TIMING_TEST)
	// The timing self-test runs once. With VHAL_TIMING_TEST_WDT it ends in a watchdog reset.
	DemoTimingTest::Run();
#elif defined(VHAL_ANALOG_TEST)
	// The analog self-test prints its PASS and FAIL lines once, over RTT.
	DemoAnalogTest::Run();
#elif defined(VHAL_UART_I2C_TEST)
	// The UART and I2C self-test runs once, and then the board idles.
	DemoUartI2cTest::Run();
#elif defined(VHAL_I2C_SLAVE)
	// The I2C slave serves its register map until the board is reset.
	DemoI2cSlave::Run();
#else
	DemoNor::Run();
#endif

	// The demo has ended. The board idles, and the RTT channel keeps its last text for the host to read.
	while (true) {
		__WFI();
	}
}
