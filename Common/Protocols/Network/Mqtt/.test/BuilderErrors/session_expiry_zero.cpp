// expect: MQTT: SessionExpiry() needs a disconnectedMs above 0
#include <Protocols/Network/Mqtt/BrokerBuilder.h>
#include <Protocols/Network/Mqtt/MemoryBrokerSessionStore.h>
#include <Protocols/Network/Mqtt/SocketListener.h>


static_assert(Mqtt::BrokerBuilder().Listener<Mqtt::SocketListener<>>().SessionStore<Mqtt::MemoryBrokerSessionStore<1U, 1U, 8U, 1U, 23U, 8U, 512U, true>>()
	.SessionExpiry(0U).GetSettings().maxClients == 4U);
