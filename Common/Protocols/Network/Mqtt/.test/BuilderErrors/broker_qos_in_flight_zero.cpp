// expect: MQTT: QualityOfService() needs an inFlightPerClient from 1 to 65535 messages
#include <Protocols/Network/Mqtt/BrokerBuilder.h>
#include <Protocols/Network/Mqtt/SocketListener.h>


static_assert(Mqtt::BrokerBuilder().Listener<Mqtt::SocketListener<>>().QualityOfService(Mqtt::QualityOfService::AtLeastOnce, 0U).GetSettings().maxClients == 0U);
