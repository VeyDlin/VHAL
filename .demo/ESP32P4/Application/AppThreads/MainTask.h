#pragma once
#include <Application.h>
#include <DemoVubSd/DemoVubSd.h>


// The demo's task. ESP-IDF counts the task stack in bytes. The stack's frames, the SD driver's calls and printf() run on this task.
class MainTask : public ThreadStatic<8192> {
public:
	void Execute() override {
		DemoVubSd::Run();
	}
};
