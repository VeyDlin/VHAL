// expect: MQTT: Clock<&fn>() is missing
#include <Protocols/Network/Mqtt/ClientBuilder.h>
#include <Protocols/Network/Mqtt/SocketTransport.h>


static_assert(Mqtt::ClientBuilder().Transport<Mqtt::SocketTransport<>>().Check());
