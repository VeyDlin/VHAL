// expect: needs a type that satisfies Mqtt::Transport
#include <Protocols/Network/Mqtt/ClientBuilder.h>


static_assert(Mqtt::ClientBuilder().Transport<int>().Check());
