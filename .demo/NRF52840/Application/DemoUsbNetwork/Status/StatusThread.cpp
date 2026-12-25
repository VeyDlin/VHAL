#include <DemoUsbNetwork/Status/StatusThread.h>
#include <System/System.h>
#include <UsbNetwork/Network/NetworkStack.h>
#include <Utilities/Result/Result.h>
#include <chrono>


using namespace std::chrono_literals;


namespace DemoUsbNetwork {
namespace {
	constexpr std::chrono::milliseconds LinePeriod = 1000ms;


	// A count or a stack depth on the line: the number, or a dash when the port gives none.
	void PrintCount(Result<uint32> count) {
		if (count.IsOk()) {
			System::console << count.Value();
		} else {
			System::console << "-";
		}
	}
}


// The line: the uptime, the frames and the drops of the link and of the stack, then the unused stack of each thread in bytes.
void StatusThread::Execute() {
	for (;;) {
		SleepUntil(LinePeriod);

		TcpIp::InterfaceStatistics stackCounts = GetRunner().Call([](Stack& stack) -> TcpIp::InterfaceStatistics {
			return stack.GetStatistics();
		});
		NetworkNcm::Counters linkCounts = GetNetwork().GetCounters();

		System::console << "status ms " << static_cast<uint32>(System::GetMs());
		System::console << " rx " << linkCounts.framesReceived << " tx " << linkCounts.framesSent;
		System::console << " dropRx " << linkCounts.framesDroppedReceive << " dropTx " << linkCounts.framesDroppedSend;
		System::console << " stackFrames " << stackCounts.framesReceived << " stackMalformed " << stackCounts.framesMalformed;
		System::console << " stack tcpip ";
		PrintCount(GetRunner().GetUnusedStackBytes());
		for (const ThreadEntry& entry : GetThreads()) {
			System::console << " " << entry.name << " ";
			PrintCount(entry.thread->GetUnusedStackBytes());
		}

		System::console << Console::endl;
	}
}
}
