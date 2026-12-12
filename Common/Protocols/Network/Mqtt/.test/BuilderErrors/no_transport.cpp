// expect: MQTT: Transport<T>() is missing
#include <Protocols/Network/Mqtt/ClientBuilder.h>


static uint32 NowMs() {
	return 0U;
}


static_assert(Mqtt::ClientBuilder().Clock<&NowMs>().Check());
