// expect: MQTT: Authorizer<TopicPrefixAuthorizer>() needs an authenticator that binds the Client Identifier
#include <Protocols/Network/Mqtt/BrokerBuilder.h>
#include <Protocols/Network/Mqtt/SocketListener.h>


static uint32 NowMs() {
	return 0U;
}


static_assert(Mqtt::BrokerBuilder().Listener<Mqtt::SocketListener<>>().Clock<&NowMs>().Authorizer<Mqtt::TopicPrefixAuthorizer>().Check());
