#pragma once
#define VHAL_RTOS
#define VHAL_RTOS_TIMER
#include <VHAL.h>
#include <Utilities/Callback/Function.h>


template<std::size_t stackSize>
class Watchdog: public Timer<stackSize> {
public:
	Callback::Function<void()> onEnd;

public:
	Watchdog() {
		RTOS::CreateThread(*this);
	}
	
	virtual void Execute() override {
		if(onEnd) {
			onEnd();
			this->autoReload = false;
		}
	}
};
