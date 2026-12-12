// expect: needs a type that satisfies Mqtt::Authorizer
#include <Protocols/Network/Mqtt/BrokerBuilder.h>


static_assert(Mqtt::BrokerBuilder().Authorizer<int>().GetSettings().subscriptionCount == 16U);
