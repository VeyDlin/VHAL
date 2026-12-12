// expect: below the smallest CONNECT packet
#include <Protocols/Network/Mqtt/ClientBuilder.h>


static_assert(Mqtt::ClientBuilder().MaxPacketSize(13U).WriteTimeout(1000U).GetSettings().maxPacketSize == 13U);
