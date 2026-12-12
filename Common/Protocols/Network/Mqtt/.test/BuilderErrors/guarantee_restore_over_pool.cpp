// expect: MQTT: GuaranteeRestore() is refused: maxClients times perClient is above the pool count
#include <Protocols/Network/Mqtt/BrokerBuilder.h>


static_assert(Mqtt::BrokerBuilder().MaxClients(4U).Subscriptions(7U, 64U, 2U).GuaranteeRestore().CheckSubscriptionGuarantee());
