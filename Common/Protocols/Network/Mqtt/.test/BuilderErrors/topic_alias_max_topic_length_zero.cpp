// expect: MQTT: TopicAliases() needs a maxTopicLength from 1 to 65535 bytes
#include <Protocols/Network/Mqtt/ClientBuilder.h>


// A table entry of 0 bytes cannot keep a topic, so the builder refuses a maxTopicLength of 0.
static_assert(Mqtt::ClientBuilder().Version5().TopicAliases(4U, 4U, 0U).GetSettings().topicAliasMaxTopicLength == 1U);
