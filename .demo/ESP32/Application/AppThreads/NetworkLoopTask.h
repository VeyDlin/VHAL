#pragma once
#include <DemoNetworkLoop/DemoNetworkLoop.h>
#include <NetworkLoopBoard.h>
#include <OS/Thread.h>


// The thread of the network loop self-test. It runs the self-test for ever, so its Execute does not return.
class NetworkLoopTask : public OS::ThreadStatic<OS::StackWords(NetworkLoopBoard::testerStackWords)> {
public:
	void Execute() override {
		DemoNetworkLoop::Run(*this);
	}
};
