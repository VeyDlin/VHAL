// Configuration of the MQTT broker for the size table, over the fake listener. The core is always built: four clients, a subscription pool of 16,
// the accept and the poll, the application's Publish, the message handler and the statistics. The flags add one module each:
//   SIZE_RETAINED       1: Retained<MemoryRetainedStore<4, 32, 64>>, and the application's Publish with retain set.
//   SIZE_WILL           1: Will(), with the default lengths.
//   SIZE_QUALITY        1: QualityOfService(AtLeastOnce, 4), 2: QualityOfService(ExactlyOnce, 4); the application's Publish uses that quality.
//   SIZE_AUTHORIZATION  1: Authenticator<StaticCredentials> over a table of two users, with Authorizer<TopicPrefixAuthorizer>.
//   SIZE_SESSION        1: SessionStore<MemoryBrokerSessionStore<4, 4, 32, 4>>.
//   SIZE_EXPIRY         1: the session store with last-seen times (KeepsLastSeen) and SessionExpiry(60000). It replaces SIZE_SESSION's store.
//   SIZE_CAP            1: the subscription pool with a per-client cap of 4 and GuaranteeRestore().
#include "SizeWire.h"
#include <Protocols/Network/Mqtt/Broker.h>
#include <Protocols/Network/Mqtt/BrokerAuthentication.h>
#include <Protocols/Network/Mqtt/BrokerBuilder.h>
#include <Protocols/Network/Mqtt/MemoryBrokerSessionStore.h>
#include <Protocols/Network/Mqtt/MemoryRetainedStore.h>
#include <array>


#ifndef SIZE_RETAINED
#define SIZE_RETAINED 0
#endif

#ifndef SIZE_WILL
#define SIZE_WILL 0
#endif

#ifndef SIZE_QUALITY
#define SIZE_QUALITY 0
#endif

#ifndef SIZE_AUTHORIZATION
#define SIZE_AUTHORIZATION 0
#endif

#ifndef SIZE_SESSION
#define SIZE_SESSION 0
#endif

#ifndef SIZE_EXPIRY
#define SIZE_EXPIRY 0
#endif

#ifndef SIZE_CAP
#define SIZE_CAP 0
#endif


#if SIZE_CAP
#define SIZE_POOL_CALL .Subscriptions(16U, 64U, 4U).GuaranteeRestore()
#else
#define SIZE_POOL_CALL .Subscriptions(16U)
#endif

#if SIZE_RETAINED
#define SIZE_RETAINED_CALL .Retained<Mqtt::MemoryRetainedStore<4U, 32U, 64U>>()
#else
#define SIZE_RETAINED_CALL
#endif

#if SIZE_WILL
#define SIZE_WILL_CALL .Will()
#else
#define SIZE_WILL_CALL
#endif

#if SIZE_QUALITY == 2
#define SIZE_QUALITY_CALL .QualityOfService(Mqtt::QualityOfService::ExactlyOnce, 4U)
#elif SIZE_QUALITY == 1
#define SIZE_QUALITY_CALL .QualityOfService(Mqtt::QualityOfService::AtLeastOnce, 4U)
#else
#define SIZE_QUALITY_CALL
#endif

#if SIZE_AUTHORIZATION
#define SIZE_AUTHORIZATION_CALL .Authenticator<SizeAuthenticator>().Authorizer<Mqtt::TopicPrefixAuthorizer>()
#else
#define SIZE_AUTHORIZATION_CALL
#endif

#if SIZE_EXPIRY
#define SIZE_SESSION_CALL .SessionStore<Mqtt::MemoryBrokerSessionStore<4U, 4U, 32U, 4U, 23U, 8U, 512U, true>>().SessionExpiry(60000U)
#elif SIZE_SESSION
#define SIZE_SESSION_CALL .SessionStore<Mqtt::MemoryBrokerSessionStore<4U, 4U, 32U, 4U>>()
#else
#define SIZE_SESSION_CALL
#endif


// The users of the authenticator. An empty clientIdentifier binds the entry to its user name (BrokerAuthentication.h).
inline constexpr std::array<Mqtt::Credential, 2U> sizeUsers{ { { "alice", "secret", "" }, { "bob", "hunter2", "" } } };
using SizeAuthenticator = Mqtt::StaticCredentials<2U, sizeUsers>;


using SizeBroker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder()
		.Listener<SizeListener>()
		.Clock<&SizeClock>()
		.MaxClients(4U)
		SIZE_POOL_CALL
		SIZE_RETAINED_CALL
		SIZE_WILL_CALL
		SIZE_QUALITY_CALL
		SIZE_AUTHORIZATION_CALL
		SIZE_SESSION_CALL;
}>;


SizeListener sizeListener;
SizeBroker sizeBroker(sizeListener);


void SizeOnMessage(const SizeBroker::Message& message) {
	SizeSink(static_cast<uint32>(message.topic.size()) + static_cast<uint32>(message.payload.size()));
}


void SizeRun() {
	sizeBroker.SetMessageHandler(&SizeOnMessage);

	std::array<uint8, 8> payload{};
	Mqtt::PublishOptions options;
	options.quality = static_cast<Mqtt::QualityOfService>(SIZE_QUALITY);
	options.retain = SIZE_RETAINED != 0;
	SizeSink(static_cast<uint32>(sizeBroker.Publish("size/topic", payload, options)));

	for (uint32 pass = 0U; pass < 4U; pass++) {
		SizeSink(static_cast<uint32>(sizeBroker.Poll(SizeClock())));
	}

	SizeSink(static_cast<uint32>(sizeBroker.GetClientCount()));
	SizeSink(sizeBroker.GetStatistics().accepted);
	SizeSink(static_cast<uint32>(sizeBroker.Close()));
}
