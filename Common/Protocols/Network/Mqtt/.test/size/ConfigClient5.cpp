// Configuration of the MQTT 5.0 client for the size table, over the fake transport: the same program as ConfigClient.cpp, built with Version5(). The
// core is always built: Connect, a QoS 0 Publish, the keep-alive in Poll, the message handler and Disconnect. The flags add one module each:
//   SIZE_SUBSCRIPTIONS  1: Subscriptions(4, 32), with a Subscribe and an Unsubscribe.
//   SIZE_QUALITY        1: QualityOfService(AtLeastOnce, 4), 2: QualityOfService(ExactlyOnce, 4); the publish and Flush use that quality.
//   SIZE_STORE          1: SessionStore<MemorySessionStore<4, 4, 64, 64>>, with Clean Session 0 on Connect. It needs SIZE_QUALITY above 0.
//   SIZE_RECONNECT      1: Reconnect(), with its connection handler.
//   SIZE_PROPERTIES     1: the quality publish carries the PUBLISH properties (a payload format indicator, a message expiry, a content type, a response
//                          topic and correlation data). It needs SIZE_QUALITY above 0.
//   SIZE_TOPIC_ALIAS    1: TopicAliases(4, 4), so the CONNECT carries Topic Alias Maximum 4, and the publish takes the outbound aliases.
#include "SizeWire.h"
#include <Protocols/Network/Mqtt/Client.h>
#include <Protocols/Network/Mqtt/ClientBuilder.h>
#include <Protocols/Network/Mqtt/MemorySessionStore.h>
#include <System/System.h>
#include <array>


#ifndef SIZE_SUBSCRIPTIONS
#define SIZE_SUBSCRIPTIONS 0
#endif

#ifndef SIZE_QUALITY
#define SIZE_QUALITY 0
#endif

#ifndef SIZE_STORE
#define SIZE_STORE 0
#endif

#ifndef SIZE_RECONNECT
#define SIZE_RECONNECT 0
#endif

#ifndef SIZE_PROPERTIES
#define SIZE_PROPERTIES 0
#endif

#ifndef SIZE_TOPIC_ALIAS
#define SIZE_TOPIC_ALIAS 0
#endif


#if SIZE_SUBSCRIPTIONS
#define SIZE_SUBSCRIPTIONS_CALL .Subscriptions(4U, 32U)
#else
#define SIZE_SUBSCRIPTIONS_CALL
#endif

#if SIZE_QUALITY == 2
#define SIZE_QUALITY_CALL .QualityOfService(Mqtt::QualityOfService::ExactlyOnce, 4U)
#elif SIZE_QUALITY == 1
#define SIZE_QUALITY_CALL .QualityOfService(Mqtt::QualityOfService::AtLeastOnce, 4U)
#else
#define SIZE_QUALITY_CALL
#endif

#if SIZE_STORE
#define SIZE_STORE_CALL .SessionStore<Mqtt::MemorySessionStore<4U, 4U, 64U, 64U>>()
#else
#define SIZE_STORE_CALL
#endif

#if SIZE_RECONNECT
#define SIZE_RECONNECT_CALL .Reconnect()
#else
#define SIZE_RECONNECT_CALL
#endif

#if SIZE_TOPIC_ALIAS
#define SIZE_TOPIC_ALIAS_CALL .TopicAliases(4U, 4U)
#else
#define SIZE_TOPIC_ALIAS_CALL
#endif


using SizeClient = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder()
		.Version5()
		.Transport<SizeTransport>()
		.Clock<&SizeClock>()
		SIZE_SUBSCRIPTIONS_CALL
		SIZE_QUALITY_CALL
		SIZE_STORE_CALL
		SIZE_RECONNECT_CALL
		SIZE_TOPIC_ALIAS_CALL;
}>;


// The platform's wait of the reconnect module (System::DelayMs, Periphery/System/System.cpp). The size program gives it a stub that the
// clock sink keeps, so the reconnect wait links without the platform code. Only the reconnect rows reference it.
void System::DelayMs(uint32 delay) {
	SizeSink(delay);
}


SizeTransport sizeTransport;
SizeClient sizeClient(sizeTransport);


void SizeOnMessage(const SizeClient::Message& message) {
	SizeSink(static_cast<uint32>(message.topic.size()) + static_cast<uint32>(message.payload.size()));
}


void SizeOnDelivery(uint16 packetIdentifier, ResultStatus status) {
	SizeSink(static_cast<uint32>(packetIdentifier) + static_cast<uint32>(status));
}


void SizeOnConnection(Mqtt::ConnectionEvent event, ResultStatus status) {
	SizeSink(static_cast<uint32>(event) + static_cast<uint32>(status));
}


void SizeRun() {
	sizeClient.SetMessageHandler(&SizeOnMessage);

	SizeClient::ConnectOptions options;
	options.clientIdentifier = "size";
	options.keepAliveSeconds = 30U;
#if SIZE_STORE
	options.cleanSession = false;
#endif

	std::array<uint8, 8> payload{};
	SizeSink(static_cast<uint32>(sizeClient.Connect("broker", 1883U, options)));
	SizeSink(static_cast<uint32>(sizeClient.Publish("size/topic", payload)));
	SizeSink(static_cast<uint32>(sizeClient.Poll(SizeClock())));

#if SIZE_SUBSCRIPTIONS
	SizeSink(static_cast<uint32>(sizeClient.Subscribe("size/topic/filter", &SizeOnMessage)));
	SizeSink(static_cast<uint32>(sizeClient.Unsubscribe("size/topic/filter")));
#endif

#if SIZE_QUALITY > 0
	sizeClient.SetDeliveryHandler(&SizeOnDelivery);
	SizeClient::PublishOptions publishOptions;
	publishOptions.quality = static_cast<Mqtt::QualityOfService>(SIZE_QUALITY);
#if SIZE_PROPERTIES
	publishOptions.properties.payloadFormatIndicator = 1U;
	publishOptions.properties.messageExpiryIntervalSeconds = 60U;
	publishOptions.properties.contentType = "text/plain";
	publishOptions.properties.responseTopic = "size/reply";
	publishOptions.properties.correlationData = payload;
#endif
	Result<uint16> published = sizeClient.Publish("size/topic", payload, publishOptions);
	SizeSink(published.IsOk() ? static_cast<uint32>(published.Value()) : 0U);
	SizeSink(static_cast<uint32>(sizeClient.Flush(SizeClock())));
#endif

#if SIZE_RECONNECT
	sizeClient.SetConnectionHandler(&SizeOnConnection);
#endif

	SizeSink(sizeClient.IsConnected() ? 1U : 0U);
	SizeSink(static_cast<uint32>(sizeClient.Disconnect()));
}
