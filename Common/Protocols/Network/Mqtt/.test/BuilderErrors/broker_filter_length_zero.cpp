// expect: MQTT: Subscriptions() needs a maxFilterLength from 1 to 65535 bytes
#include <Protocols/Network/Mqtt/BrokerBuilder.h>
#include <Protocols/Network/Mqtt/SocketListener.h>


static_assert(Mqtt::BrokerBuilder().Listener<Mqtt::SocketListener<>>().Subscriptions(4U, 0U).GetSettings().subscriptionCount == 4U);
