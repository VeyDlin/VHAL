// expect: MQTT: TopicAliases() needs Version5()
#include <Protocols/Network/Mqtt/ClientBuilder.h>
#include <Protocols/Network/Mqtt/SocketTransport.h>


static uint32 Now() {
	return 0U;
}


// The topic aliases are an MQTT 5.0 feature, so a builder without Version5() refuses them in Check().
static_assert(Mqtt::ClientBuilder()
	.Transport<Mqtt::SocketTransport<>>()
	.Clock<&Now>()
	.TopicAliases(4U, 4U)
	.Check()
);
