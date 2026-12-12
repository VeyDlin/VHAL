// expect: MQTT: MaxClients() is below 1
#include <Protocols/Network/Mqtt/BrokerBuilder.h>
#include <Protocols/Network/Mqtt/SocketListener.h>


static_assert(Mqtt::BrokerBuilder().Listener<Mqtt::SocketListener<>>().MaxClients(0U).GetSettings().maxClients == 0U);
