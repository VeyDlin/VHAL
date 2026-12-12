// expect: MQTT: Will() needs a maxTopicLength of at least 1 byte
#include <Protocols/Network/Mqtt/BrokerBuilder.h>
#include <Protocols/Network/Mqtt/SocketListener.h>


static_assert(Mqtt::BrokerBuilder().Listener<Mqtt::SocketListener<>>().Will(0U).GetSettings().willEnabled);
