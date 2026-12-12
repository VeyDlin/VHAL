// The broker's explicit instantiation (issue #166): template class Mqtt::Broker<build> instantiates every non-template member, so each member
// that names a module's field or helper must be constrained or guarded by that module. Each explicit instantiation below is one build: every
// module off, each module on alone (the retained store, the will, QoS 1, QoS 2, the authenticator, the authenticator with the authorizer, the
// session store, the session store with the session expiry, the per-client cap of the subscriptions with its guarantee) and everything on. The file must compile for each of them, and the check in main
// constructs the broker with every module off. A member that breaks in one build fails this translation unit, whether or not any test calls it.
#include "FakeListener.h"
#include <VhalCheck.h>
#include <Protocols/Network/Mqtt/Broker.h>
#include <Protocols/Network/Mqtt/BrokerAuthentication.h>
#include <Protocols/Network/Mqtt/BrokerBuilder.h>
#include <Protocols/Network/Mqtt/ConnectPacket.h>
#include <Protocols/Network/Mqtt/MemoryBrokerSessionStore.h>
#include <Protocols/Network/Mqtt/MemoryRetainedStore.h>
#include <Utilities/DataTypes.h>
#include <optional>
#include <span>
#include <string_view>


static uint32 InstantiationNowMs() {
	return 0U;
}


using InstantiationListener = FakeListener<8U>;


// The policies of the builds. They accept every CONNECT and allow every PUBLISH and SUBSCRIBE, so only the module is under test.
class InstantiationAuthenticator {
public:
	Mqtt::ConnectReturnCode Authenticate(std::string_view clientIdentifier, std::optional<std::string_view> userName,
		std::optional<std::span<const uint8>> password) {
		static_cast<void>(clientIdentifier);
		static_cast<void>(userName);
		static_cast<void>(password);
		return Mqtt::ConnectReturnCode::Accepted;
	}
};


class InstantiationAuthorizer {
public:
	bool MayPublish(std::string_view clientIdentifier, std::string_view topicOrFilter) {
		static_cast<void>(clientIdentifier);
		static_cast<void>(topicOrFilter);
		return true;
	}


	bool MaySubscribe(std::string_view clientIdentifier, std::string_view topicOrFilter) {
		static_cast<void>(clientIdentifier);
		static_cast<void>(topicOrFilter);
		return true;
	}
};


using InstantiationRetainedStore = Mqtt::MemoryRetainedStore<4U, 32U, 64U>;
using InstantiationSessionStore = Mqtt::MemoryBrokerSessionStore<2U, 4U, 32U, 2U>;
using InstantiationExpiryStore = Mqtt::MemoryBrokerSessionStore<2U, 4U, 32U, 2U, 23U, 8U, 512U, true>;


static constexpr auto buildEveryModuleOff = +[] {
	return Mqtt::BrokerBuilder().Listener<InstantiationListener>().Clock<&InstantiationNowMs>();
};

static constexpr auto buildRetainedOnly = +[] {
	return Mqtt::BrokerBuilder().Listener<InstantiationListener>().Clock<&InstantiationNowMs>().Retained<InstantiationRetainedStore>();
};

static constexpr auto buildWillOnly = +[] {
	return Mqtt::BrokerBuilder().Listener<InstantiationListener>().Clock<&InstantiationNowMs>().Will();
};

static constexpr auto buildQualityOneOnly = +[] {
	return Mqtt::BrokerBuilder().Listener<InstantiationListener>().Clock<&InstantiationNowMs>().QualityOfService(Mqtt::QualityOfService::AtLeastOnce);
};

// The QoS 2 module comes with the QoS 1 module, since ExactlyOnce builds both (BrokerBuilder::QualityOfService).
static constexpr auto buildQualityTwoOnly = +[] {
	return Mqtt::BrokerBuilder().Listener<InstantiationListener>().Clock<&InstantiationNowMs>().QualityOfService(Mqtt::QualityOfService::ExactlyOnce);
};

static constexpr auto buildAuthenticatorOnly = +[] {
	return Mqtt::BrokerBuilder().Listener<InstantiationListener>().Clock<&InstantiationNowMs>().Authenticator<InstantiationAuthenticator>();
};

static constexpr auto buildAuthenticatorAndAuthorizer = +[] {
	return Mqtt::BrokerBuilder().Listener<InstantiationListener>().Clock<&InstantiationNowMs>().Authenticator<InstantiationAuthenticator>()
		.Authorizer<InstantiationAuthorizer>();
};

static constexpr auto buildSessionStoreOnly = +[] {
	return Mqtt::BrokerBuilder().Listener<InstantiationListener>().Clock<&InstantiationNowMs>().SessionStore<InstantiationSessionStore>();
};

static constexpr auto buildSessionExpiryOnly = +[] {
	return Mqtt::BrokerBuilder().Listener<InstantiationListener>().Clock<&InstantiationNowMs>().SessionStore<InstantiationExpiryStore>()
		.SessionExpiry(1000U);
};

static constexpr auto buildSubscriptionCapOnly = +[] {
	return Mqtt::BrokerBuilder().Listener<InstantiationListener>().Clock<&InstantiationNowMs>().Subscriptions(16U, 64U, 2U).GuaranteeRestore();
};

static constexpr auto buildEveryModuleOn = +[] {
	return Mqtt::BrokerBuilder().Listener<InstantiationListener>().Clock<&InstantiationNowMs>().Retained<InstantiationRetainedStore>().Will()
		.QualityOfService(Mqtt::QualityOfService::ExactlyOnce).Authenticator<InstantiationAuthenticator>().Authorizer<InstantiationAuthorizer>()
		.SessionStore<InstantiationExpiryStore>().SessionExpiry(1000U).Subscriptions(16U, 64U, 2U).GuaranteeRestore();
};


template class Mqtt::Broker<buildEveryModuleOff>;
template class Mqtt::Broker<buildRetainedOnly>;
template class Mqtt::Broker<buildWillOnly>;
template class Mqtt::Broker<buildQualityOneOnly>;
template class Mqtt::Broker<buildQualityTwoOnly>;
template class Mqtt::Broker<buildAuthenticatorOnly>;
template class Mqtt::Broker<buildAuthenticatorAndAuthorizer>;
template class Mqtt::Broker<buildSessionStoreOnly>;
template class Mqtt::Broker<buildSessionExpiryOnly>;
template class Mqtt::Broker<buildSubscriptionCapOnly>;
template class Mqtt::Broker<buildEveryModuleOn>;


int main() {
	InstantiationListener listener;
	Mqtt::Broker<buildEveryModuleOff> broker(listener);
	VHAL_CHECK(broker.GetClientCount() == 0U);
	VHAL_CHECK(broker.GetStatistics().accepted == 0U);
	return VhalCheck::Finish("TestBrokerInstantiation");
}
