// expect: needs a type that satisfies Mqtt::ClientSessionStore
#include <Protocols/Network/Mqtt/ClientBuilder.h>


static_assert(Mqtt::ClientBuilder().SessionStore<int>().GetSettings().inFlightCount == 0U);
