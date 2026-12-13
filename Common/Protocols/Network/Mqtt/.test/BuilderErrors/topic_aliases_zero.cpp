// expect: MQTT: TopicAliases() needs at least one of the inbound and outbound counts above 0
#include <Protocols/Network/Mqtt/ClientBuilder.h>


// With no inbound and no outbound aliases there is no table to build, so the builder refuses the call.
static_assert(Mqtt::ClientBuilder().Version5().TopicAliases(0U, 0U).GetSettings().topicAliasInbound == 0U);
