// expect: MQTT: QualityOfService(ExactlyOnce) is not built
#include <Protocols/Network/Mqtt/ClientBuilder.h>


static_assert(Mqtt::ClientBuilder().QualityOfService(Mqtt::QualityOfService::ExactlyOnce).GetSettings().inFlightCount == 0U);
