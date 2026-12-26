#pragma once
#include <OS/Thread.h>


namespace DemoBleLoop {


// The thread of the BLE loop check. The check runs for ever, so Execute does not return.
class BleLoopThread : public OS::ThreadStatic<OS::StackWords(1024)> {
public:
	void Execute() override;
};


}
