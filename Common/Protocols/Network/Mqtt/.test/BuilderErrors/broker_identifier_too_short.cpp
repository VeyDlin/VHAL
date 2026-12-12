// expect: below 23, the shortest Client Identifier
#include <Protocols/Network/Mqtt/BrokerBuilder.h>


static_assert(Mqtt::BrokerBuilder().MaxClientIdentifierLength(22U).GetSettings().maxClientIdentifierLength == 22U);
