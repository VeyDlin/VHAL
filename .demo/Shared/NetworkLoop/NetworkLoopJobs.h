#pragma once
// The threads of the self-test besides the runners. A worker runs one job at a time: the tester gives it a function and an argument, and asks
// whether it has finished. The workers are created once and never end, since the OS layer cannot end a thread, so a case reuses them. The
// HTTP server thread runs the server for the life of the program.
#include <NetworkLoopBoard.h>
#include <OS/Thread.h>
#include <atomic>
#include <chrono>
#include <cstddef>


namespace NetworkLoop {


using JobFunction = void (*)(void* argument);


inline constexpr std::size_t workerCount = 8U;


// A thread that waits for a job, runs it, and waits again.
class Worker : public OS::ThreadStatic<OS::StackWords(NetworkLoopBoard::workerStackWords)> {
private:
	static constexpr OS::tTaskEventMask startBit = 1U;
	JobFunction function = nullptr;
	void* argument = nullptr;
	std::atomic<bool> finished{ true };


public:
	void Execute() override {
		for (;;) {
			if ((WaitForSignal(std::chrono::milliseconds(1000), startBit) & startBit) != 0U) {
				function(argument);
				finished.store(true);
			}
		}
	}


	// Gives the worker a job. The caller checks IsFinished() first: a job that is still running is not replaced.
	void Begin(JobFunction next, void* given) {
		function = next;
		argument = given;
		finished.store(false);
		Signal(startBit);
	}


	bool IsFinished() const {
		return finished.load();
	}
};


// The thread of the HTTP server: it serves the connections, then sleeps until the stack has something new. Its Execute is in
// NetworkLoopHttp.cpp, with the server.
class HttpServerThread : public OS::ThreadStatic<OS::StackWords(NetworkLoopBoard::workerStackWords)> {
public:
	void Execute() override;
};


inline HttpServerThread httpServerThread;


// Creates the workers, with the names job0 to job7, at the priority of the board.
void StartWorkers();


// The worker with this index, and its name.
Worker& WorkerAt(std::size_t index);
const char* WorkerName(std::size_t index);


// Gives the worker with this index a job. False when the worker still runs its last job.
bool StartJobOn(std::size_t index, JobFunction function, void* argument);


// Waits, for at most limitMs, until the worker has finished its job. True when it has.
bool WaitForJob(std::size_t index, uint32 limitMs);


}
