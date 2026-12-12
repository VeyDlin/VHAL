// expect: MQTT: SessionExpiry() needs a store that keeps sessions and their last-seen times
#include <Protocols/Network/Mqtt/BrokerBuilder.h>
#include <Protocols/Network/Mqtt/MemoryBrokerSessionStore.h>
#include <Protocols/Network/Mqtt/SocketListener.h>


static_assert(Mqtt::BrokerBuilder().Listener<Mqtt::SocketListener<>>().SessionStore<Mqtt::MemoryBrokerSessionStore<1U, 1U, 8U, 1U>>().SessionExpiry(1000U)
	.GetSettings().maxClients == 4U);
