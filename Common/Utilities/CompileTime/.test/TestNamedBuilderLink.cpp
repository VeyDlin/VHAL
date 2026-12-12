#include <Protocols/Network/Mqtt/Client.h>
#include <Protocols/Network/Mqtt/ClientBuilder.h>
#include "FakeTransport.h"


// The regression of #167: a named builder lambda links at -O0. Its body is emitted as a function, and the checks in it must
// not reference the undefined error functions at run time. The test is built with -O0 (see CMakeLists.txt), so the body is
// not dropped as it is at -O1.


static uint32 nowMs() {
	return 0U;
}


static constexpr auto namedClientBuilder = +[] {
	return Mqtt::ClientBuilder().Transport<FakeTransport>().Clock<&nowMs>();
};
using TestClient = Mqtt::Client<namedClientBuilder>;


int main() {
	FakeTransport transport;
	TestClient client(transport);
	if (client.IsConnected()) {
		return 1;
	}

	return 0;
}
