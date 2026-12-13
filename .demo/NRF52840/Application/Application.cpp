#include <Application.h>
#include <DemoNor/DemoNor.h>
#if defined(VHAL_BENCH_USB)
#include <DemoUsbBench/DemoUsbBench.h>
#elif defined(VHAL_RECORD_LOG)
#include <DemoRecordLog/DemoRecordLog.h>
#elif defined(VHAL_LOG_DOWNLOAD)
#include <DemoLogDownload/DemoLogDownload.h>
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
#elif defined(VHAL_RECORD_LOG)
	// The record log target runs its phases once.
	DemoRecordLog::Run();
#elif defined(VHAL_LOG_DOWNLOAD)
	// The log download runs until the board is reset.
	DemoLogDownload::Run();
#else
	DemoNor::Run();
#endif

	// The demo has ended. The board idles, and the RTT channel keeps its last text for the host to read.
	while (true) {
		__WFI();
	}
}
