#pragma once
#include <Application.h>



class McuWatchDogTask: public ThreadStatic<128> {
public:
	virtual void Execute() override {
		Bsp::mcuWatchDog.SetParameters({ 10000 });
		auto deadline = Bsp::mcuWatchDog.GetDeadlineMs() / 2;
		Bsp::mcuWatchDog.Start();
		while (true) {
			Bsp::mcuWatchDog.Reset();
			Sleep(1ms * deadline);
		}
	}
};
