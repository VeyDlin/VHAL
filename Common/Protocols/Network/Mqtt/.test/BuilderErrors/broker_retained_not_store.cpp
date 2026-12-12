// expect: needs a type that satisfies Mqtt::RetainedStore
#include <Protocols/Network/Mqtt/BrokerBuilder.h>


static_assert(Mqtt::BrokerBuilder().Retained<int>().GetSettings().subscriptionCount == 16U);
