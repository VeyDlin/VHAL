#pragma once
#include <Application.h>
#include <DemoLedStrip/DemoLedStrip.h>


// The LED strip demo's task. The strip and its transport are static, so the stack holds only the frames.
class LedStripTask : public ThreadStatic<4096> {
public:
	void Execute() override {
		DemoLedStrip::Run();
	}
};
