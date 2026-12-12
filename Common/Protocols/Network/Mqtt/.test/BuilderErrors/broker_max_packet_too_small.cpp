// expect: MQTT: MaxPacketSize() is below the smallest CONNECT packet
#include <Protocols/Network/Mqtt/BrokerBuilder.h>
#include <Protocols/Network/Mqtt/SocketListener.h>


static_assert(Mqtt::BrokerBuilder().Listener<Mqtt::SocketListener<>>().MaxPacketSize(13U).GetSettings().maxPacketSize == 13U);
