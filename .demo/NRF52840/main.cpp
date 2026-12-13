#include <Bsp.h>
#if defined(VHAL_BENCH_USB)
#include <DemoUsbBench/DemoUsbBench.h>
#elif defined(VHAL_RECORD_LOG)
#include <DemoRecordLog/DemoRecordLog.h>
#else
#include <DemoNor/DemoNor.h>
#endif


int main(void) {
	ResultStatus status = Bsp::Init();
	if (status != ResultStatus::ok) {
		// The clock did not start. The board stays here, so the RTT channel shows nothing and the fault is a stop in the debugger.
		while (true) {}
	}

#if defined(VHAL_BENCH_USB)
	// The USB bench runs until the board is reset; its main loop sleeps when there is no work.
	DemoUsbBench::Run(status);
#elif defined(VHAL_RECORD_LOG)
	// The record log target runs its phases once, then the board idles below.
	DemoRecordLog::Run();
#else
	DemoNor::Run();
#endif

	// The test has ended. The board idles, and the RTT channel keeps its last text for the host to read.
	while (true) {
		__WFI();
	}

	return 0;
}
