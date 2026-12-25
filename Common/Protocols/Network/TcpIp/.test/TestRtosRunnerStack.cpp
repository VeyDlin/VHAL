#include "RtosRunnerSupport.h"
#include <Protocols/Network/TcpIp/RtosRunner.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>


// The unused stack of the runner's thread, as the status page of the demo asks for it. The host port cannot measure a thread's stack, so it
// answers notSupported, before the runner starts and after it.
using namespace RunnerTest;


namespace {
// Asks the runner for the count before and after its thread starts. The threads are detached, so the pair is never destroyed.
void CheckHostAnswersNotSupported() {
	RunnerPair<> *pair = new RunnerPair<>(true, true);

	Result<uint32> before = pair->clientRunner.GetUnusedStackBytes();
	VHAL_CHECK(before.IsErr());
	VHAL_CHECK_EQ(before.Error(), ResultStatus::notSupported);

	pair->Start();

	Result<uint32> after = pair->clientRunner.GetUnusedStackBytes();
	VHAL_CHECK(after.IsErr());
	VHAL_CHECK_EQ(after.Error(), ResultStatus::notSupported);
}
}


int main() {
	CheckHostAnswersNotSupported();
	VhalCheck::ExitNow("TestRtosRunnerStack");
}
