// expect: MQTT: GuaranteeRestore() needs a per-client cap
#include <Protocols/Network/Mqtt/BrokerBuilder.h>


static_assert(Mqtt::BrokerBuilder().Subscriptions(8U, 64U).GuaranteeRestore().CheckSubscriptionGuarantee());
