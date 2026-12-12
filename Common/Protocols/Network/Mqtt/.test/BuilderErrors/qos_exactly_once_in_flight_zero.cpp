// expect: MQTT: QualityOfService(ExactlyOnce) needs an inFlight from 1 to 65534 entries
#include <Protocols/Network/Mqtt/ClientBuilder.h>


static_assert(Mqtt::ClientBuilder().QualityOfService(Mqtt::QualityOfService::ExactlyOnce, 0U).GetSettings().inFlightCount == 0U);
