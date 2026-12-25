#include "NetworkLoopJobs.h"
#include <OS/Rtos.h>
#include <chrono>


namespace NetworkLoop {
namespace {


constexpr uint32 pollMs = 2U;
constexpr const char* workerNames[workerCount] = { "job0", "job1", "job2", "job3", "job4", "job5", "job6", "job7" };
Worker workers[workerCount];


}


void StartWorkers() {
	for (std::size_t index = 0U; index < workerCount; index++) {
		OS::Rtos::CreateThread(workers[index], NetworkLoopBoard::workerPriority, workerNames[index]);
	}
}


Worker& WorkerAt(std::size_t index) {
	return workers[index];
}


const char* WorkerName(std::size_t index) {
	return workerNames[index];
}


bool StartJobOn(std::size_t index, JobFunction function, void* argument) {
	if (!workers[index].IsFinished()) {
		return false;
	}

	workers[index].Begin(function, argument);
	return true;
}


bool WaitForJob(std::size_t index, uint32 limitMs) {
	uint32 started = NetworkLoopBoard::NowMs();
	while (!workers[index].IsFinished()) {
		if (NetworkLoopBoard::NowMs() - started >= limitMs) {
			return false;
		}

		OS::Rtos::Sleep(std::chrono::milliseconds(pollMs));
	}

	return true;
}


}
