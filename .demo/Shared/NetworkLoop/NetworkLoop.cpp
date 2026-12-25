#include "NetworkLoop.h"
#include "NetworkLoopCases.h"
#include "NetworkLoopCommon.h"
#include "NetworkLoopJobs.h"
#include "NetworkLoopRig.h"
#include <NetworkLoopBoard.h>
#include <OS/Rtos.h>
#include <chrono>


namespace NetworkLoop {
namespace {


constexpr uint32 roundPeriodMs = 30000U;
constexpr uint32 waitStepMs = 100U;
constexpr uint32 minimumUnusedStackBytes = 512U;
constexpr const char* stackCaseName = "unused stacks";
uint32 passCount = 0U;
uint32 failCount = 0U;


// Stops the self-test. It is called when the set-up fails, and it is printed first.
void Halt(const char* step) {
	Out() << "set-up failed: " << step << Console::endl;
	for (;;) {
		OS::Rtos::Sleep(std::chrono::milliseconds(1000));
	}
}


RtosRunnerSettings SettingsNamed(const char* name) {
	RtosRunnerSettings settings;
	settings.priority = NetworkLoopBoard::runnerPriority;
	settings.name = name;
	return settings;
}


// Connects the wire, sets the addresses, and starts the threads: the runners, the workers, and the HTTP server with its listener on port 80.
// It is called once, before the first round.
void StartSelfTest() {
	Link::Connect(rig.serverLink, rig.clientLink);
	if (rig.serverStack.SetAddress(addressServer, netmask24, noAddress) != ResultStatus::ok) {
		Halt("the server address");
	}

	if (rig.clientStack.SetAddress(addressClient, netmask24, noAddress) != ResultStatus::ok) {
		Halt("the client address");
	}

	InitGateCase();
	StartWorkers();
	SocketListenerAdapter::Parameters parameters;
	parameters.port = httpServicePort;
	parameters.backlog = 2U;
	if (rig.httpListener.SetParameters(parameters) != ResultStatus::ok) {
		Halt("the HTTP listener");
	}

	ConfigureHttpServer();
	if (rig.serverRunner.Start(SettingsNamed(serverRunnerName)) != ResultStatus::ok) {
		Halt("the server runner");
	}

	if (rig.clientRunner.Start(SettingsNamed(clientRunnerName)) != ResultStatus::ok) {
		Halt("the client runner");
	}

	if (rig.gateRunner.Start(SettingsNamed(gateRunnerName)) != ResultStatus::ok) {
		Halt("the gate runner");
	}

	OS::Rtos::CreateThread(httpServerThread, NetworkLoopBoard::workerPriority, httpThreadName);
}


// Prints the unused stack of one thread, and tells whether it has the margin.
bool ReportStack(const char* label, const Result<uint32>& unused) {
	if (unused.IsErr()) {
		Out() << "  stack " << label << ": not measured" << Console::endl;
		return false;
	}

	Out() << "  stack " << label << ": " << unused.Value() << " bytes unused" << Console::endl;
	return unused.Value() >= minimumUnusedStackBytes;
}


// Returns when the clock has reached the target, with a step of waitStepMs.
void WaitUntil(uint32 targetMs) {
	while (static_cast<int32>(NetworkLoopBoard::NowMs() - targetMs) < 0) {
		OS::Rtos::Sleep(std::chrono::milliseconds(waitStepMs));
	}
}


}


void Pass(const char* name) {
	passCount++;
	Out() << "PASS " << name << Console::endl;
}


void Fail(const char* name, const char* reason) {
	failCount++;
	Out() << "FAIL " << name << ": " << reason << Console::endl;
}


void RunStackCase(const OS::IThread& self) {
	bool ok = true;
	if (!ReportStack("tcpip-server", rig.serverRunner.GetUnusedStackBytes())) {
		ok = false;
	}

	if (!ReportStack("tcpip-client", rig.clientRunner.GetUnusedStackBytes())) {
		ok = false;
	}

	if (!ReportStack("tcpip-gate", rig.gateRunner.GetUnusedStackBytes())) {
		ok = false;
	}

	if (!ReportStack("http-server", httpServerThread.GetUnusedStackBytes())) {
		ok = false;
	}

	for (std::size_t index = 0U; index < workerCount; index++) {
		if (!ReportStack(WorkerName(index), WorkerAt(index).GetUnusedStackBytes())) {
			ok = false;
		}
	}

	if (!ReportStack("netloop", self.GetUnusedStackBytes())) {
		ok = false;
	}

	if (ok) {
		Pass(stackCaseName);
	} else {
		Fail(stackCaseName, "a thread has less than 512 bytes of stack unused, or its stack cannot be measured");
	}
}


void Run(const OS::IThread& self) {
	Out() << "network loop self-test" << Console::endl;
	StartSelfTest();
	for (uint32 round = 1U;; round++) {
		uint32 started = NetworkLoopBoard::NowMs();
		passCount = 0U;
		failCount = 0U;
		Out() << "round " << round << ", free heap " << NetworkLoopBoard::FreeHeapBytes() << " bytes" << Console::endl;
		RunEchoCase();
		RunTransferCase();
		RunTransferWithLossCase();
		RunFourConnectionsCase();
		RunHttpCase();
		RunGateCases();
		RunGateControl();
		RunCloseCases();
		RunStackCase(self);
		Out() << "RESULT " << passCount << " passed, " << failCount << " failed" << Console::endl;
		Out() << "round " << round << ", free heap " << NetworkLoopBoard::FreeHeapBytes() << " bytes at the end" << Console::endl;
		WaitUntil(started + roundPeriodMs);
	}
}


}
