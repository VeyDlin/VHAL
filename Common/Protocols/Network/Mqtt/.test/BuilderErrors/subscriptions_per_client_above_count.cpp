// expect: MQTT: Subscriptions() needs a perClient that is not above count
#include <Protocols/Network/Mqtt/BrokerBuilder.h>


static_assert(Mqtt::BrokerBuilder().Subscriptions(2U, 64U, 3U).GetSettings().subscriptionCount == 2U);
