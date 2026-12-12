// expect: MQTT: Reconnect() needs an initialDelayMs of at least 1 millisecond
#include <Protocols/Network/Mqtt/ClientBuilder.h>


static_assert(Mqtt::ClientBuilder().Reconnect(0U, 1000U).GetSettings().reconnect);
