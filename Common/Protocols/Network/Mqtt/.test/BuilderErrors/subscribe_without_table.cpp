// expect: MQTT: Subscribe() needs a subscription table
#include <Protocols/Network/Mqtt/Client.h>
#include <Protocols/Network/Mqtt/SocketTransport.h>


static uint32 Now() {
	return 0U;
}


using Client = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder().Transport<Mqtt::SocketTransport<>>().Clock<&Now>();
}>;


void Subscribe(Client& client) {
	client.Subscribe("a/b", nullptr);
}
