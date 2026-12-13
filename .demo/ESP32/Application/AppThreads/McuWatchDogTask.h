#pragma once
#include <Application.h>


class McuWatchDogTask : public ThreadStatic<2048> {
public:
	void Execute() override {
		Bsp::mcuWatchDog.SetParameters({ 10000 });
		const uint32 deadline = Bsp::mcuWatchDog.GetDeadlineMs() / 2;
		Bsp::mcuWatchDog.Start();

		while (true) {
			Bsp::mcuWatchDog.Reset();
			Sleep(1ms * deadline);
		}
	}
};
