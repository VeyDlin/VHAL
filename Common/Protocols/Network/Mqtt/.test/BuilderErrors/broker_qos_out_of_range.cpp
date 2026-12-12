// expect: MQTT: QualityOfService() needs a QoS of 0, 1 or 2
#include <Protocols/Network/Mqtt/BrokerBuilder.h>
#include <Protocols/Network/Mqtt/SocketListener.h>


static_assert(Mqtt::BrokerBuilder().Listener<Mqtt::SocketListener<>>().QualityOfService(static_cast<Mqtt::QualityOfService>(3U)).GetSettings().maxClients == 0U);
