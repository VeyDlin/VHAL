#pragma once
#include <DemoBleLoop/DemoBleLoop.h>
#include <OS/Thread.h>


// The thread of the BLE loop check. The check runs for ever, so Execute does not return.
class BleLoopTask : public OS::ThreadStatic<OS::StackWords(1024)> {
public:
	void Execute() override {
		DemoBleLoop::Run(*this);
	}
};
