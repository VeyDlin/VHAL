// expect: MQTT: Reconnect() needs a maximumDelayMs that is not below initialDelayMs
#include <Protocols/Network/Mqtt/ClientBuilder.h>


static_assert(Mqtt::ClientBuilder().Reconnect(1000U, 999U).GetSettings().reconnect);
