#pragma once
#include <OS/Thread.h>


namespace DemoUsbNetwork {
	// The status line of the nRF52840 demo: one line on the console (RTT) each second. It runs at the lowest priority of the demo, and it holds
	// the stack only while it copies the statistics, so it does not change the rates of the link.
	class StatusThread : public OS::ThreadStatic<OS::StackWords(256U)> {
	public:
		StatusThread() = default;
		StatusThread(const StatusThread&) = delete;
		StatusThread& operator=(const StatusThread&) = delete;


		void Execute() override;
	};
}
