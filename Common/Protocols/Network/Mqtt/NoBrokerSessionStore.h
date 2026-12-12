#pragma once
// The session store of a broker that keeps no sessions, which is the default (BrokerSessionStore.h). Its keepsSession is false, and it has no other
// member, so it is an empty class, and the broker holds it at no cost. The broker never calls it: a Clean Session 0 client gets Session Present 0,
// as before the store was built (MQTT 3.2.2.2), and nothing is kept after its connection closes.
#include <Protocols/Network/Mqtt/BrokerSessionStore.h>


namespace Mqtt {


class NoBrokerSessionStore {
public:
	static constexpr bool keepsSession = false;
};


static_assert(BrokerSessionStore<NoBrokerSessionStore>, "MQTT: NoBrokerSessionStore must satisfy Mqtt::BrokerSessionStore");


}
