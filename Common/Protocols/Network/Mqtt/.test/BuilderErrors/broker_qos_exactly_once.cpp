// expect: MQTT: QualityOfService(ExactlyOnce) is refused for now
#include <Protocols/Network/Mqtt/BrokerBuilder.h>
#include <Protocols/Network/Mqtt/SocketListener.h>


static_assert(Mqtt::BrokerBuilder().Listener<Mqtt::SocketListener<>>().QualityOfService(Mqtt::QualityOfService::ExactlyOnce).GetSettings().maxClients == 0U);
