// expect: MQTT: SessionExpiry() needs a store that keeps sessions and their last-seen times
#include <Protocols/Network/Mqtt/BrokerBuilder.h>
#include <Protocols/Network/Mqtt/SocketListener.h>


static_assert(Mqtt::BrokerBuilder().Listener<Mqtt::SocketListener<>>().SessionExpiry(1000U).GetSettings().maxClients == 4U);
