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
#include <type_traits>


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


// The MQTT 5.0 client (Version5()): each build of the list above with the 5.0 version, and one with the 5.0 members that the 3.1.1 builds do not
// have (AssignedIdentifierLength, which the server's Client Identifier is copied into). Each member behind a requires clause (GetServerLimits,
// GetLastReasonCode, Disconnect(reason)) is instantiated with the 5.0 client, and the 3.1.1 client above has none of them.
static constexpr auto buildVersion5EveryModuleOff = +[] {
	return Mqtt::ClientBuilder().Version5().Transport<FakeTransport>().Clock<&InstantiationNowMs>();
};

static constexpr auto buildVersion5Subscriptions = +[] {
	return Mqtt::ClientBuilder().Version5().Transport<FakeTransport>().Subscriptions(4U).Clock<&InstantiationNowMs>();
};

static constexpr auto buildVersion5QualityOne = +[] {
	return Mqtt::ClientBuilder().Version5().Transport<FakeTransport>().QualityOfService(Mqtt::QualityOfService::AtLeastOnce, 4U)
		.Clock<&InstantiationNowMs>();
};

static constexpr auto buildVersion5QualityTwoStore = +[] {
	return Mqtt::ClientBuilder().Version5().Transport<FakeTransport>().QualityOfService(Mqtt::QualityOfService::ExactlyOnce, 4U)
		.SessionStore<Mqtt::MemorySessionStore<4U, 4U, 64U, 64U>>().Clock<&InstantiationNowMs>();
};

static constexpr auto buildVersion5Reconnect = +[] {
	return Mqtt::ClientBuilder().Version5().Transport<FakeTransport>().Reconnect().Clock<&InstantiationNowMs>();
};

static constexpr auto buildVersion5EveryModuleOn = +[] {
	return Mqtt::ClientBuilder().Version5().Transport<FakeTransport>().Subscriptions(4U).QualityOfService(Mqtt::QualityOfService::ExactlyOnce, 4U)
		.SessionStore<Mqtt::MemorySessionStore<4U, 4U, 64U, 64U>>().Reconnect().AssignedIdentifierLength(32U).Clock<&InstantiationNowMs>();
};

// The topic aliases (TopicAliases()): the inbound table alone, the outbound table alone, and every module on with both tables. Each flag of the client
// is then built once, with the other off, so a member that names one table must be constrained or guarded by its own flag.
static constexpr auto buildVersion5InboundAliasesOnly = +[] {
	return Mqtt::ClientBuilder().Version5().Transport<FakeTransport>().TopicAliases(4U, 0U).Clock<&InstantiationNowMs>();
};

static constexpr auto buildVersion5OutboundAliasesOnly = +[] {
	return Mqtt::ClientBuilder().Version5().Transport<FakeTransport>().TopicAliases(0U, 4U, 32U).Clock<&InstantiationNowMs>();
};

static constexpr auto buildVersion5TopicAliasesEverythingOn = +[] {
	return Mqtt::ClientBuilder().Version5().Transport<FakeTransport>().Subscriptions(4U).QualityOfService(Mqtt::QualityOfService::ExactlyOnce, 4U)
		.SessionStore<Mqtt::MemorySessionStore<4U, 4U, 64U, 64U>>().Reconnect().TopicAliases(4U, 4U, 32U).Clock<&InstantiationNowMs>();
};


template class Mqtt::Client<buildEveryModuleOff>;
template class Mqtt::Client<buildSubscriptionsOnly>;
template class Mqtt::Client<buildQualityOneOnly>;
template class Mqtt::Client<buildQualityTwoOnly>;
template class Mqtt::Client<buildSessionStoreWithQualityOne>;
template class Mqtt::Client<buildReconnectOnly>;
template class Mqtt::Client<buildEveryModuleOn>;
template class Mqtt::Client<buildVersion5EveryModuleOff>;
template class Mqtt::Client<buildVersion5Subscriptions>;
template class Mqtt::Client<buildVersion5QualityOne>;
template class Mqtt::Client<buildVersion5QualityTwoStore>;
template class Mqtt::Client<buildVersion5Reconnect>;
template class Mqtt::Client<buildVersion5EveryModuleOn>;
template class Mqtt::Client<buildVersion5InboundAliasesOnly>;
template class Mqtt::Client<buildVersion5OutboundAliasesOnly>;
template class Mqtt::Client<buildVersion5TopicAliasesEverythingOn>;


// The Message of a 3.1.1 client is the fields alone, and the MQTT 5.0 Message adds the properties: the 3.1.1 code of the PUBLISH path is then the same
// code as before the properties (the size table checks it).
static_assert(std::is_same_v<Mqtt::Client<buildEveryModuleOff>::Message, Mqtt::Client<buildEveryModuleOff>::MessageFields>);
static_assert(std::is_same_v<Mqtt::Client<buildVersion5EveryModuleOn>::Message, Mqtt::Client<buildVersion5EveryModuleOn>::MessageVersion5>);


int main() {
	FakeTransport transport;
	Mqtt::Client<buildEveryModuleOff> client(transport);
	VHAL_CHECK(!client.IsConnected());

	FakeTransport version5Transport;
	Mqtt::Client<buildVersion5EveryModuleOn> version5Client(version5Transport);
	VHAL_CHECK(!version5Client.IsConnected());
	VHAL_CHECK(version5Client.GetLastReasonCode() == Mqtt::Version5::ReasonCode::Success);
	VHAL_CHECK(version5Client.GetServerLimits().receiveMaximum == 65535U);

	FakeTransport aliasTransport;
	Mqtt::Client<buildVersion5TopicAliasesEverythingOn> aliasClient(aliasTransport);
	VHAL_CHECK(!aliasClient.IsConnected());
	VHAL_CHECK(aliasClient.GetServerLimits().topicAliasMaximum == 0U);
	return VhalCheck::Finish("TestClientInstantiation");
}
