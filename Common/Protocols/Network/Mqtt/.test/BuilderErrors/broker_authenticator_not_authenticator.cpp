// expect: needs a type that satisfies Mqtt::Authenticator
#include <Protocols/Network/Mqtt/BrokerBuilder.h>


static_assert(Mqtt::BrokerBuilder().Authenticator<int>().GetSettings().subscriptionCount == 16U);
