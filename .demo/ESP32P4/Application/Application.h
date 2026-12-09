#pragma once
#include <BSP.h>

using namespace OS;


class Application {
public:
	static class MainTask main;


public:
	static void Init();


private:
	static void InitSystemHandle();
};
