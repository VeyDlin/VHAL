// expect: MQTT: Listener<T>() is missing
#include <Protocols/Network/Mqtt/BrokerBuilder.h>


static uint32 NowMs() {
	return 0U;
}


static_assert(Mqtt::BrokerBuilder().Clock<&NowMs>().Check());
