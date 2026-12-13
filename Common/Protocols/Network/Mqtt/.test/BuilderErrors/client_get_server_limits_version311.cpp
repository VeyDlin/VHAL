// expect: GetServerLimits
#include <Protocols/Network/Mqtt/Client.h>
#include <Protocols/Network/Mqtt/SocketTransport.h>


static uint32 Now() {
	return 0U;
}


using Client = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder().Transport<Mqtt::SocketTransport<>>().Clock<&Now>();
}>;


// GetServerLimits() exists only for a client built with Version5(): a 3.1.1 client has no server limits.
void Limits(Client& client) {
	static_cast<void>(client.GetServerLimits());
}
