#pragma once
#include <Bsp.h>
#include "sdkconfig.h"

using namespace OS;


class Application {
public:
	static class MainTask main;
	static class McuWatchDogTask mcuWatchDog;
#ifdef CONFIG_VHAL_DEMO_WEBSOCKET_SERVER
	static class WebSocketServerTask webSocketServer;
#endif
#ifdef CONFIG_VHAL_DEMO_PARTITION_STORE
	static class PartitionStoreTask partitionStore;
#endif
#ifdef CONFIG_VHAL_DEMO_LED_STRIP
	static class LedStripTask ledStrip;
#endif
#ifdef CONFIG_VHAL_DEMO_NETWORK_LOOP
	static class NetworkLoopTask networkLoop;
#endif
#ifdef CONFIG_VHAL_DEMO_BLE_LOOP
	static class BleLoopTask bleLoop;
#endif


private:
	static constexpr bool useWatchDog = false;


public:
	static void Init();


private:
	static void InitSystemHandle();
};
