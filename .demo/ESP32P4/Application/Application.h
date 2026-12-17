#pragma once
#include <Bsp.h>
#include "sdkconfig.h"

using namespace OS;


class Application {
public:
#ifdef CONFIG_VHAL_DEMO_WEBSOCKET_CLIENT
	static class WebSocketClientTask webSocketClient;
#else
	static class MainTask main;
#endif


public:
	static void Init();


private:
	static void InitSystemHandle();
};
