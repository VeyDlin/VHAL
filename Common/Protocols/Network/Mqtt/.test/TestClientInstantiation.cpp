// The client's explicit instantiation (issue #166): template class Mqtt::Client<build> instantiates every non-template member, so each member
// that names a module's field or helper must be constrained or guarded by that module. Each explicit instantiation below is one build: every
// module off, each module on alone (subscriptions, QoS 1, QoS 2, the session store with QoS 1, the reconnect module), and everything on. The
// file must compile for each of them, and the check in main constructs the client with every module off. A member that breaks in one build
// fails this translation unit, whether or not any test calls it.
#include "FakeTransport.h"
#include <VhalCheck.h>
#include <Protocols/Network/Mqtt/Client.h>
#include <Protocols/Network/Mqtt/MemorySessionStore.h>
#include <Utilities/DataTypes.h>


static uint32 InstantiationNowMs() {
	return 0U;
}


static constexpr auto buildEveryModuleOff = +[] {
	return Mqtt::ClientBuilder().Transport<FakeTransport>().Clock<&InstantiationNowMs>();
};

static constexpr auto buildSubscriptionsOnly = +[] {
	return Mqtt::ClientBuilder().Transport<FakeTransport>().Subscriptions(4U).Clock<&InstantiationNowMs>();
};

static constexpr auto buildQualityOneOnly = +[] {
	return Mqtt::ClientBuilder().Transport<FakeTransport>().QualityOfService(Mqtt::QualityOfService::AtLeastOnce, 4U).Clock<&InstantiationNowMs>();
};

static constexpr auto buildQualityTwoOnly = +[] {
	return Mqtt::ClientBuilder().Transport<FakeTransport>().QualityOfService(Mqtt::QualityOfService::ExactlyOnce, 4U).Clock<&InstantiationNowMs>();
};

// A session store needs QualityOfService above AtMostOnce (ClientBuilder::Check), so this build has QoS 1 as well.
static constexpr auto buildSessionStoreWithQualityOne = +[] {
	return Mqtt::ClientBuilder().Transport<FakeTransport>().QualityOfService(Mqtt::QualityOfService::AtLeastOnce, 4U)
		.SessionStore<Mqtt::MemorySessionStore<4U, 4U, 64U, 64U>>().Clock<&InstantiationNowMs>();
};

static constexpr auto buildReconnectOnly = +[] {
	return Mqtt::ClientBuilder().Transport<FakeTransport>().Reconnect().Clock<&InstantiationNowMs>();
};

static constexpr auto buildEveryModuleOn = +[] {
	return Mqtt::ClientBuilder().Transport<FakeTransport>().Subscriptions(4U).QualityOfService(Mqtt::QualityOfService::ExactlyOnce, 4U)
		.SessionStore<Mqtt::MemorySessionStore<4U, 4U, 64U, 64U>>().Reconnect().Clock<&InstantiationNowMs>();
};


template class Mqtt::Client<buildEveryModuleOff>;
template class Mqtt::Client<buildSubscriptionsOnly>;
template class Mqtt::Client<buildQualityOneOnly>;
template class Mqtt::Client<buildQualityTwoOnly>;
template class Mqtt::Client<buildSessionStoreWithQualityOne>;
template class Mqtt::Client<buildReconnectOnly>;
template class Mqtt::Client<buildEveryModuleOn>;


int main() {
	FakeTransport transport;
	Mqtt::Client<buildEveryModuleOff> client(transport);
	VHAL_CHECK(!client.IsConnected());
	return VhalCheck::Finish("TestClientInstantiation");
}
