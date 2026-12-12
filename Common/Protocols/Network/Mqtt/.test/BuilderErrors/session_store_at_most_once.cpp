// expect: needs QualityOfService() above AtMostOnce
#include <Protocols/Network/Mqtt/ClientBuilder.h>
#include <Protocols/Network/Mqtt/ConnectionSessionStore.h>
#include <Protocols/Network/Mqtt/SocketTransport.h>


static uint32 NowMs() {
	return 0U;
}


static_assert(Mqtt::ClientBuilder().Transport<Mqtt::SocketTransport<>>().Clock<&NowMs>().SessionStore<Mqtt::ConnectionSessionStore<4U, 4U>>().Check());
