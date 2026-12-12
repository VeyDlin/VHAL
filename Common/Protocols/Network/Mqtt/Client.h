#pragma once
// The MQTT client core, for MQTT 3.1.1 (sections 3.1, 3.2, 3.3, 3.12 to 3.14, and the rules of 4.1 to 4.4 and 4.8 that they use). It has
// CONNECT and CONNACK, PUBLISH at QoS 0, the keep-alive with PINGREQ and PINGRESP, DISCONNECT, and the subscriptions of SUBSCRIBE and
// UNSUBSCRIBE, each with its own handler. The subscriptions are built by Subscriptions() (ClientBuilder.h) and cost nothing when they are
// not chosen. QoS 1 is the module of QualityOfService(AtLeastOnce, inFlight) (InFlightTable.h): the PUBLISH at QoS 1 with its PUBACK, the
// subscriptions at QoS 1, the incoming QoS 1 messages, and Flush. With the module off it costs nothing. QoS 2, the will and the session
// store come in later parts, with their own builder methods.
//
// The client is built by ClientBuilder, as Client<+[] { return Mqtt::ClientBuilder().Transport<T>().MaxPacketSize(512).Clock<&fn>(); }>.
// Its buffers are std::arrays sized from MaxPacketSize: nothing is allocated, and no exception is thrown. The client is not thread-safe:
// one task drives every call, as WebSocketClient is driven. It has no task of its own, so it runs with or without an RTOS. Time comes
// from the clock in the builder, and every time check is a wrap-safe difference (Utilities/Time/Ticks.h).
//
// The transport is the Mqtt::Transport concept of Transport.h. Every write uses the builder's WriteTimeout. A write that fails or times
// out, and a read error, closes the connection: a partly sent packet leaves the stream out of step, and the caller starts again with
// Connect. A protocol violation closes the connection too (MQTT 3.1.1 section 4.8, MQTT-4.8.0-1), and then Poll or Connect returns the
// error.
//
// The client refuses an inbound packet that the server must not send. These are the packets a client never receives (the direction
// column of MQTT 3.1.1 Table 2.1: CONNECT, SUBSCRIBE, UNSUBSCRIBE, PINGREQ and DISCONNECT are client to server), a second CONNACK, and an
// acknowledgement of a packet that this core has not sent (PUBREC, PUBREL and PUBCOMP always, and PUBACK unless the QoS 1 module is built
// and the identifier is in flight). A SUBACK or an UNSUBACK is accepted only while the Subscribe or Unsubscribe that sent its packet waits
// for it, and any other one is refused the same way. The PUBLISH at QoS 2 is always refused, and the one at QoS 1 when the module is off.
#include <Protocols/Network/Mqtt/ClientBuilder.h>
#include <Protocols/Network/Mqtt/ConnectPacket.h>
#include <Protocols/Network/Mqtt/Data.h>
#include <Protocols/Network/Mqtt/InFlightTable.h>
#include <Protocols/Network/Mqtt/Packet.h>
#include <Protocols/Network/Mqtt/PacketReceiver.h>
#include <Protocols/Network/Mqtt/PublishPacket.h>
#include <Protocols/Network/Mqtt/SubscribePacket.h>
#include <Protocols/Network/Mqtt/SubscriptionTable.h>
#include <Protocols/Network/Mqtt/Topic.h>
#include <Protocols/Network/Mqtt/Transport.h>
#include <Utilities/Callback/Function.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <Utilities/Time/Ticks.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string_view>


namespace Mqtt {


template <auto build>
class Client {
public:
	// The arguments of Connect. The will comes with a later part.
	struct ConnectOptions {
		// The Client Identifier (MQTT 3.1.3.1). Its bytes must be a UTF-8 string of at most 65535 bytes, or Connect returns invalidData.
		std::string_view clientIdentifier;

		// The Clean Session flag (MQTT 3.1.2.4). With false, the server may keep the session of an earlier connection (Session Present).
		bool cleanSession = true;

		// The Keep Alive in seconds (MQTT 3.1.2.10). 0 turns the keep-alive off.
		uint16 keepAliveSeconds = 60U;

		std::optional<std::string_view> userName;
		std::optional<std::span<const uint8>> password;

		// How long Connect waits for the CONNACK, in milliseconds.
		uint32 timeoutMs = 5000U;
	};


	// One PUBLISH that the server sent. The views are valid only during the call of the handler: they point into the receive buffer.
	struct Message {
		std::string_view topic;
		std::span<const uint8> payload;
		QualityOfService quality = QualityOfService::AtMostOnce;
		bool retain = false;
		bool duplicate = false;
	};

	// The arguments of the Publish overload that takes a quality. A quality above the one the builder built returns notSupported.
	struct PublishOptions {
		QualityOfService quality = QualityOfService::AtMostOnce;
		bool retain = false;
	};

	// The handler that a message goes to: the handler of a subscription, or the catch-all of SetMessageHandler.
	using HandlerType = Callback::Function<void(const Message&)>;

	// The handler of the QoS 1 outcomes (SetDeliveryHandler): called with ok when a PUBACK arrives, and with noConnection for each PUBLISH
	// that a close leaves unacknowledged.
	using DeliveryHandlerType = Callback::Function<void(uint16 packetIdentifier, ResultStatus status)>;


private:
	using BuilderType = decltype(build());
	using TransportType = typename BuilderType::TransportType;

	static constexpr BuilderType builder = build();
	static constexpr bool checked = BuilderType::Check();
	static_assert(checked, "MQTT: the client builder was not checked");

	static constexpr ClientSettings settings = builder.GetSettings();
	static constexpr std::size_t maxPacketSize = settings.maxPacketSize;
	static constexpr uint32 writeTimeoutMs = settings.writeTimeoutMs;
	static constexpr std::size_t subscriptionCount = settings.subscriptionCount;
	static constexpr std::size_t subscriptionMaxFilterLength = settings.subscriptionMaxFilterLength;
	static constexpr QualityOfService highestQuality = settings.highestQuality;
	static constexpr std::size_t inFlightCount = settings.inFlightCount;

	// True when the QoS 1 module is built. Every QoS 1 code of the client is under an if constexpr on this value.
	static constexpr bool qualityOneBuilt = settings.highestQuality != QualityOfService::AtMostOnce;
	static constexpr uint32 (*clockFunction)() = BuilderType::clockFunction;
	static constexpr ProtocolVersion version = ProtocolVersion::Version311;

	// One subscription slot of the table, with its handler and its filter.
	using SlotType = SubscriptionSlot<HandlerType, subscriptionMaxFilterLength>;

	// The transport the client drives. It is not owned: the caller keeps it for the life of the client.
	TransportType& transport;

	// The catch-all handler of incoming PUBLISH packets, for a message that no subscription takes. Empty until SetMessageHandler, and then
	// such a message is dropped.
	HandlerType messageHandler;

	PacketReceiver<maxPacketSize> receiver;
	std::array<uint8, maxPacketSize> sendBuffer{};

	bool connected = false;
	bool pingOutstanding = false;

	// True while a message handler runs. The calls that would change the connection or the receive buffer from inside a handler return
	// busy, and Publish and Disconnect are allowed (see HandlePublish).
	bool dispatching = false;
	uint16 keepAliveSeconds = 0U;

	// The next Packet Identifier (MQTT 3.1.1 section 2.3.1). It starts at 1 and skips 0 when it wraps. The SUBSCRIBE part, and the QoS 1 part,
	// use it, and each one skips an identifier that is in flight.
	uint16 nextPacketIdentifier = 1U;

	// The clock time at the end of the last write, and at the PINGREQ that is waiting for its PINGRESP.
	uint32 lastSendMs = 0U;
	uint32 pingSentMs = 0U;

	// The subscriptions and the acknowledgement that a Subscribe or an Unsubscribe waits for. With no Subscriptions() in the builder this is
	// an empty class with no members, and it takes no space.
	[[no_unique_address]] SubscriptionTable<HandlerType, subscriptionCount, subscriptionMaxFilterLength> subscriptions{};

	// The in-flight table of the QoS 1 module, with the delivery handler. With the module off it is an empty class, as the table above is.
	[[no_unique_address]] InFlightTable<DeliveryHandlerType, inFlightCount> outbound{};


public:
	explicit Client(TransportType& transportRef) : transport(transportRef) {
	}


	// Opens the transport to host and port, sends CONNECT and waits for the CONNACK until options.timeoutMs has passed. It returns:
	//   ok             the server accepted the connection (CONNACK code 0);
	//   busy           the client is already connected, or the call is made from a message handler; nothing is sent;
	//   timeout        no CONNACK arrived in time;
	//   protocolError  the first packet was not a CONNACK, or the CONNACK broke a MUST (Session Present with a non-zero code, or with
	//                  CleanSession set, MQTT-3.2.2-1), or its code is reserved;
	//   notSupported, invalidParameter, serviceUnavailable, authenticationFailed, authorizationFailed
	//                  the server refused the connection with code 1, 2, 3, 4 or 5 (MQTT 3.1.1 section 3.2.2.3, Table 3.1), as the mapping
	//                  of ConnectReturnStatus gives;
	//   anything else  the transport's error, or the error of the packet decoder.
	// A refused connection, and every error after the connection opened, closes the transport. A CONNECT that does not fit the send
	// buffer returns bufferOverflow, and then the transport is closed.
	ResultStatus Connect(const char* host, uint16 port, const ConnectOptions& options) {
		if (dispatching || connected) {
			return ResultStatus::busy;
		}

		ResultStatus status = transport.Open(host, port);
		if (status != ResultStatus::ok) {
			return status;
		}

		receiver.Reset();
		pingOutstanding = false;
		keepAliveSeconds = options.keepAliveSeconds;

		ConnectPacket packet;
		packet.cleanSession = options.cleanSession;
		packet.keepAliveSeconds = options.keepAliveSeconds;
		packet.clientIdentifier = options.clientIdentifier;
		packet.userName = options.userName;
		packet.password = options.password;

		Writer writer{ std::span<uint8>(sendBuffer) };
		status = packet.Encode(writer);
		if (status != ResultStatus::ok) {
			transport.Close();
			return status;
		}

		status = Send(std::span<const uint8>(sendBuffer.data(), writer.GetSize()));
		if (status != ResultStatus::ok) {
			return status;
		}

		return WaitForConnectAcknowledge(options.cleanSession, options.timeoutMs);
	}


	// Sends one PUBLISH at QoS 0 (MQTT 3.1.1 section 3.3). The head (fixed and variable header) is written into the send buffer, and the payload
	// is written from the caller's span with a second write, so a payload larger than MaxPacketSize is sent in full. A payload that is empty
	// is not written. It returns noConnection when the client is not connected, and the transport's error otherwise.
	ResultStatus Publish(std::string_view topic, std::span<const uint8> payload, bool retain = false) {
		if (!connected) {
			return ResultStatus::noConnection;
		}

		PublishPacket packet;
		packet.topic = topic;
		packet.payload = payload;
		packet.retain = retain;

		Writer writer{ std::span<uint8>(sendBuffer) };
		ResultStatus status = packet.EncodeHead(version, writer);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = Send(std::span<const uint8>(sendBuffer.data(), writer.GetSize()));
		if (status != ResultStatus::ok || payload.empty()) {
			return status;
		}

		return Send(payload);
	}


	// Sends one PUBLISH at the quality of options (MQTT 3.1.1 section 4.3). At QoS 0 this is the Publish above, and the result is 0, as a QoS 0
	// PUBLISH has no Packet Identifier. At QoS 1 the call takes a free entry of the in-flight table, and an identifier that no entry holds
	// (section 2.3.1), sends the PUBLISH, and returns the identifier. The PUBACK of that identifier frees the entry and calls the delivery
	// handler with ok (section 4.3.2). The payload is not copied, so the caller's bytes must stay valid until the call returns. Within one
	// connection nothing is resent: a PUBLISH is resent only after a reconnect with Clean Session 0 (section 4.4), which the session store of a
	// later part does. Until then, an entry that a close frees is reported with noConnection.
	//
	// It returns:
	//   ok (with the identifier)  the PUBLISH was sent;
	//   filled        QoS 1 and every entry of the in-flight table is in use; nothing is sent;
	//   notSupported  the quality is above the one the builder built (QualityOfService), or QoS 2; nothing is sent;
	//   noConnection  the client is not connected; nothing is sent;
	//   otherwise     the write's error, and the connection is closed. The entry is not taken, so no delivery report follows this error.
	// The quality is a value of the call, not of the type, so a quality above the built one is refused at run time, never at compile time.
	// A Publish from a message handler is allowed, as the Publish above is.
	Result<uint16> Publish(std::string_view topic, std::span<const uint8> payload, const PublishOptions& options) {
		if (!connected) {
			return ResultStatus::noConnection;
		}

		if (static_cast<uint8>(options.quality) > static_cast<uint8>(highestQuality)) {
			return ResultStatus::notSupported;
		}

		if (options.quality == QualityOfService::AtMostOnce) {
			ResultStatus status = Publish(topic, payload, options.retain);
			if (status != ResultStatus::ok) {
				return status;
			}

			return static_cast<uint16>(0U);
		}

		if constexpr (qualityOneBuilt) {
			return PublishAtLeastOnce(topic, payload, options.retain);
		}

		return ResultStatus::notSupported;
	}


	// Sets the handler of the QoS 1 outcomes (see DeliveryHandlerType). An empty handler removes it. It may be called from a message handler, as
	// SetMessageHandler may. With the QoS 1 module off the call does not compile.
	void SetDeliveryHandler(DeliveryHandlerType handler) {
		static_assert(qualityOneBuilt, "MQTT: SetDeliveryHandler() needs the QoS 1 module: give the builder .QualityOfService(QualityOfService::AtLeastOnce)");
		outbound.deliveryHandler = handler;
	}


	// Receives and handles packets until the in-flight table is empty, or until timeoutMs has passed. The receive step is the one of Poll
	// (ReceiveStep), so the keep-alive is served while it waits. It returns:
	//   ok             every PUBLISH at QoS 1 has its PUBACK, and each one reached the delivery handler with ok;
	//   timeout        timeoutMs passed with an entry still in flight. The connection stays open and the entry stays in flight, because the
	//                  PUBACK may still come: the caller may call Flush or Poll again, or Disconnect;
	//   noConnection   the client is not connected, or a close came while it waited (the close reported the entries with noConnection);
	//   busy           it is called from a message handler (nothing is received);
	//   otherwise      the error that closed the connection.
	// With the QoS 1 module off the call does not compile.
	ResultStatus Flush(uint32 timeoutMs) {
		static_assert(qualityOneBuilt, "MQTT: Flush() needs the QoS 1 module: give the builder .QualityOfService(QualityOfService::AtLeastOnce)");
		if (dispatching) {
			return ResultStatus::busy;
		}

		if (!connected) {
			return ResultStatus::noConnection;
		}

		if (outbound.IsEmpty()) {
			return ResultStatus::ok;
		}

		uint32 since = Now();
		while (true) {
			bool expired = false;
			ResultStatus status = ReceiveStep(since, timeoutMs, expired);
			if (status != ResultStatus::ok) {
				return status;
			}

			if (!connected) {
				return ResultStatus::noConnection;
			}

			if (outbound.IsEmpty()) {
				return ResultStatus::ok;
			}

			if (expired) {
				return ResultStatus::timeout;
			}
		}
	}


	// Receives and handles packets for timeoutMs of the clock, and keeps the keep-alive. Each pass of the loop is the receive step that the
	// waits of Subscribe and Unsubscribe share (ReceiveStep): the keep-alive is serviced at the current time, one Receive reads at most once
	// with the time left, and a packet that came is handled and released. Once timeoutMs has passed, the pass takes only what is already
	// readable and does not wait, and with no packet Poll returns ok. So Poll(0) takes what is readable at once and returns, and a keep-alive
	// time that falls exactly at the end of timeoutMs is served before Poll returns.
	//
	// The packets it handles are described at HandlePacket: a PUBLISH goes to the subscriptions and the catch-all (section 3.3), a PINGRESP
	// clears the outstanding PINGREQ (section 3.12.4), and an acknowledgement that a Subscribe or Unsubscribe awaits is taken by that call.
	// Any other packet is refused as described in the header. A malformed packet (decoder error) and a packet larger than MaxPacketSize
	// (PacketReceiver, outOfRange) also close the connection and return the error.
	//
	// Keep-alive (MQTT 3.1.1 section 3.1.2.10). A Keep Alive of 0 sends no PINGREQ and never closes for inactivity. Otherwise a PINGREQ is sent
	// when the Keep Alive time has passed since the last write, and no further PINGREQ is sent while one is outstanding. A PINGRESP that
	// does not arrive within the Keep Alive time after the PINGREQ closes the connection and returns timeout. The spec says the client SHOULD
	// close the network connection in that case, and it does not give the time, so the Keep Alive time is used.
	//
	// It returns busy when it is called from a message handler (nothing is received). It returns noConnection when the client is not
	// connected, when a peer close comes while polling, or when a message handler called Disconnect: the receive buffer is then reset, and
	// the loop does not read it again. Otherwise it returns the error that closed the connection.
	ResultStatus Poll(uint32 timeoutMs) {
		if (dispatching) {
			return ResultStatus::busy;
		}

		if (!connected) {
			return ResultStatus::noConnection;
		}

		uint32 since = Now();
		while (true) {
			bool expired = false;
			ResultStatus status = ReceiveStep(since, timeoutMs, expired);
			if (status != ResultStatus::ok) {
				return status;
			}

			if (!connected) {
				return ResultStatus::noConnection;
			}

			if (expired) {
				return ResultStatus::ok;
			}
		}
	}


	// Sets the catch-all handler of the incoming PUBLISH packets. It gets each message that no subscription takes (see Subscribe). Without
	// a handler, such a message is dropped. An empty Callback::Function removes the handler. It may be called from a message handler.
	void SetMessageHandler(HandlerType handler) {
		messageHandler = handler;
	}


	// Subscribes to a Topic Filter at QoS 0 (MQTT 3.1.1 section 3.8). It is the Subscribe with the quality below, at AtMostOnce.
	ResultStatus Subscribe(std::string_view filter, HandlerType handler, uint32 timeoutMs = 5000U) {
		return Subscribe(filter, handler, QualityOfService::AtMostOnce, timeoutMs);
	}


	// Subscribes to a Topic Filter at the quality requested (MQTT 3.1.1 section 3.8.3). The filter is checked (Topic::IsValidFilter), and its
	// length against the builder's maxFilterLength: a filter that is invalid or has no handler returns invalidParameter, and a longer one
	// outOfRange. A quality above the one the builder built returns notSupported. These are returned with nothing sent. The filter is copied,
	// so the caller's string need not outlive the call.
	//
	// A SUBSCRIBE for a filter that is already subscribed replaces that subscription (section 3.8.4): the handler is replaced, and the packet
	// is sent again. With no free slot the call returns filled, with nothing sent. Otherwise the slot is taken and its handler is active from
	// the moment the SUBSCRIBE is sent, because the server may send matching PUBLISH packets before the SUBACK (section 3.8.4). The call then
	// waits for the SUBACK with its Packet Identifier for timeoutMs, and it receives the other packets as Poll does.
	//
	// The SUBACK return code (section 3.9.3), one for the one Topic Filter sent:
	//   0x00, 0x01, 0x02  ok: the slot stays subscribed. The server may grant a QoS lower than the one requested, and then the messages come
	//         at the lower QoS (section 3.8.4). A grant above the requested QoS is a protocol error below.
	//   0x80  nack: the server refused the filter. The slot is freed, and the connection stays open.
	//   a code above the requested QoS  protocolError: the server granted a QoS above the requested one. The QoS of a message is the lower of
	//         its own and the granted one (section 3.8.4, MQTT-3.8.4-5 and MQTT-3.8.4-6), so a grant above the request is a violation; the
	//         connection is closed (section 4.8).
	// A SUBACK with another Packet Identifier, or with a number of return codes that is not one, is protocolError and closes the connection
	// (MQTT-3.8.4-2, MQTT-3.8.4-5). A timeout closes the connection and returns timeout. A late SUBACK would then be one that nothing awaits,
	// which is a protocol error, and the server may keep the subscription; closing clears the table on both sides, so the connection is not
	// left in an unknown state. The Keep Alive still runs during the wait, and its timeout returns timeout too.
	//
	// Not connected returns noConnection. Called from a message handler it returns busy. A write error closes the connection and returns it.
	ResultStatus Subscribe(std::string_view filter, HandlerType handler, QualityOfService quality, uint32 timeoutMs = 5000U) {
		static_assert(subscriptionCount > 0U, "MQTT: Subscribe() needs a subscription table: give the builder .Subscriptions(count)");
		if (dispatching) {
			return ResultStatus::busy;
		}

		if (!connected) {
			return ResultStatus::noConnection;
		}

		if (!handler) {
			return ResultStatus::invalidParameter;
		}

		if (!Topic::IsValidFilter(filter)) {
			return ResultStatus::invalidParameter;
		}

		if (filter.size() > subscriptionMaxFilterLength) {
			return ResultStatus::outOfRange;
		}

		if (static_cast<uint8>(quality) > static_cast<uint8>(highestQuality)) {
			return ResultStatus::notSupported;
		}

		// A repeated filter takes its own slot again, so its handler is replaced (MQTT 3.1.1 section 3.8.4).
		SlotType* slot = subscriptions.FindFilter(filter);
		if (slot == nullptr) {
			slot = subscriptions.FindFreeSlot();
			if (slot == nullptr) {
				return ResultStatus::filled;
			}
		}

		uint16 identifier = TakePacketIdentifier();
		std::array<Subscription, 1> entries{ Subscription{ filter, quality } };
		SubscribePacket packet{ identifier, SubscriptionList(std::span<const Subscription>(entries)) };
		Writer writer{ std::span<uint8>(sendBuffer) };
		ResultStatus status = packet.Encode(version, writer);
		if (status != ResultStatus::ok) {
			return status;
		}

		subscriptions.Store(*slot, filter, handler);
		status = Send(std::span<const uint8>(sendBuffer.data(), writer.GetSize()));
		if (status != ResultStatus::ok) {
			return status;
		}

		status = WaitForAcknowledgement(PacketType::SubscribeAcknowledge, identifier, timeoutMs);
		if (status != ResultStatus::ok) {
			return status;
		}

		SubscribeReturnCode code = static_cast<SubscribeReturnCode>(subscriptions.pending.returnCode);
		if (code == SubscribeReturnCode::Failure) {
			slot->active = false;
			return ResultStatus::nack;
		}

		// The granted QoS is the code itself (0, 1 or 2), and it may be lower than the one requested, never higher (MQTT 3.8.4).
		if (static_cast<uint8>(code) > static_cast<uint8>(quality)) {
			return CloseConnection(ResultStatus::protocolError);
		}

		return ResultStatus::ok;
	}


	// Unsubscribes from a Topic Filter that is subscribed, with UNSUBSCRIBE (MQTT 3.1.1 section 3.10), and waits for its UNSUBACK for timeoutMs.
	// The filter is compared character by character with the subscribed ones. A filter that is not subscribed returns notFound, with nothing
	// sent. The slot stays active until the UNSUBACK arrives, because the server may still deliver messages until then (section 3.10.4), so
	// a message in between reaches the handler. A timeout closes the connection and returns timeout, as Subscribe does.
	//
	// Not connected returns noConnection. Called from a message handler it returns busy.
	ResultStatus Unsubscribe(std::string_view filter, uint32 timeoutMs = 5000U) {
		static_assert(subscriptionCount > 0U, "MQTT: Unsubscribe() needs a subscription table: give the builder .Subscriptions(count)");
		if (dispatching) {
			return ResultStatus::busy;
		}

		if (!connected) {
			return ResultStatus::noConnection;
		}

		SlotType* slot = subscriptions.FindFilter(filter);
		if (slot == nullptr) {
			return ResultStatus::notFound;
		}

		uint16 identifier = TakePacketIdentifier();
		std::array<std::string_view, 1> filters{ slot->Filter() };
		UnsubscribePacket packet{ identifier, TopicFilterList(std::span<const std::string_view>(filters)) };
		Writer writer{ std::span<uint8>(sendBuffer) };
		ResultStatus status = packet.Encode(version, writer);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = Send(std::span<const uint8>(sendBuffer.data(), writer.GetSize()));
		if (status != ResultStatus::ok) {
			return status;
		}

		status = WaitForAcknowledgement(PacketType::UnsubscribeAcknowledge, identifier, timeoutMs);
		if (status != ResultStatus::ok) {
			return status;
		}

		slot->active = false;
		return ResultStatus::ok;
	}


	// Sends DISCONNECT (MQTT 3.1.1 section 3.14), then closes the transport and resets the receiver. After sending DISCONNECT the client
	// MUST close the network connection (section 3.14.4, MQTT-3.14.4-1), so the close happens whether or not the write succeeded. Every
	// subscription is dropped with the connection, and the caller subscribes again after the next Connect. It may be called from a message
	// handler: the loop that delivered the message then returns noConnection, and does not read the reset receiver. It returns noConnection
	// when the client is not connected, and the write's error otherwise.
	ResultStatus Disconnect() {
		if (!connected) {
			return ResultStatus::noConnection;
		}

		DisconnectPacket packet;
		Writer writer{ std::span<uint8>(sendBuffer) };
		ResultStatus status = packet.Encode(version, writer);
		if (status == ResultStatus::ok) {
			status = transport.Write(std::span<const uint8>(sendBuffer.data(), writer.GetSize()), writeTimeoutMs);
		}

		return CloseConnection(status);
	}


	bool IsConnected() const {
		return connected;
	}


private:
	// The time of the clock. Every time check takes the wrap-safe difference of two of its values (Ticks.h).
	static uint32 Now() {
		return clockFunction();
	}


	// The Keep Alive in milliseconds (MQTT 3.1.2.10). The seconds fit in 16 bits, so the product fits in 32.
	uint32 GetKeepAliveMs() const {
		return static_cast<uint32>(keepAliveSeconds) * 1000U;
	}


	// Writes bytes within writeTimeoutMs. A failure closes the connection and returns the error. A success is the time of the last write.
	ResultStatus Send(std::span<const uint8> bytes) {
		ResultStatus status = transport.Write(bytes, writeTimeoutMs);
		if (status != ResultStatus::ok) {
			return CloseConnection(status);
		}

		lastSendMs = Now();
		return ResultStatus::ok;
	}


	// Closes the transport, drops the connection state, the receive buffer and the subscriptions, and returns the reason. Every path that ends
	// the connection goes through it, so the table is empty for every connection (the caller subscribes again after Connect). The QoS 1 entries
	// still in flight are then reported with noConnection and freed (ReportInFlight), because no PUBACK can come on a closed connection.
	ResultStatus CloseConnection(ResultStatus reason) {
		transport.Close();
		connected = false;
		pingOutstanding = false;
		receiver.Reset();
		if constexpr (subscriptionCount > 0U) {
			subscriptions.Clear();
		}

		if constexpr (qualityOneBuilt) {
			ReportInFlight();
		}

		return reason;
	}


	// The receive step that Poll and the waits of Subscribe and Unsubscribe share. It services the keep-alive at the current time. It reads
	// once, with the time left of the wait that began at since, cut short at the next keep-alive time, or 0 once timeoutMs has passed. A packet
	// that came is handled and released, and its status is returned. With no packet, expired is true when timeoutMs has passed, and the
	// status is ok. A close, by an error or by a message handler, shows in the status or in connected.
	ResultStatus ReceiveStep(uint32 since, uint32 timeoutMs, bool& expired) {
		uint32 now = Now();
		ResultStatus status = ServiceKeepAlive(now);
		if (status != ResultStatus::ok) {
			return status;
		}

		bool passed = Ticks::Elapsed(now, since, timeoutMs);
		uint32 waitMs = passed ? 0U : WaitTime(now, since, timeoutMs);
		Result<bool> received = receiver.Receive(transport, version, waitMs);
		if (received.IsErr()) {
			return CloseConnection(received.Error());
		}

		expired = false;
		if (!received.Value()) {
			expired = passed;
			return ResultStatus::ok;
		}

		status = HandlePacket(receiver.GetPacket());
		receiver.Release();
		return status;
	}


	// Receives through ReceiveStep until the acknowledgement with type and identifier has arrived, or the wait has passed. The packets that
	// come meanwhile are handled as Poll does. It returns ok when the acknowledgement arrived (its return code is in the pending record),
	// noConnection when a message handler closed the connection, and otherwise the error that closed it. A wait that passes closes the
	// connection and returns timeout.
	ResultStatus WaitForAcknowledgement(PacketType type, uint16 identifier, uint32 timeoutMs) {
		subscriptions.pending = PendingAcknowledgement{};
		subscriptions.pending.waiting = true;
		subscriptions.pending.type = type;
		subscriptions.pending.packetIdentifier = identifier;

		uint32 since = Now();
		while (true) {
			bool expired = false;
			ResultStatus status = ReceiveStep(since, timeoutMs, expired);
			if (status != ResultStatus::ok) {
				subscriptions.pending.waiting = false;
				return status;
			}

			if (!connected) {
				subscriptions.pending.waiting = false;
				return ResultStatus::noConnection;
			}

			if (subscriptions.pending.arrived) {
				subscriptions.pending.waiting = false;
				return ResultStatus::ok;
			}

			if (expired) {
				subscriptions.pending.waiting = false;
				return CloseConnection(ResultStatus::timeout);
			}
		}
	}


	// The CONNACK wait of Connect. It reads with the time left, and it returns timeout (and closes) when timeoutMs has passed with no packet.
	ResultStatus WaitForConnectAcknowledge(bool cleanSession, uint32 timeoutMs) {
		uint32 since = Now();
		while (true) {
			uint32 now = Now();
			bool passed = Ticks::Elapsed(now, since, timeoutMs);
			uint32 waitMs = passed ? 0U : timeoutMs - (now - since);
			Result<bool> received = receiver.Receive(transport, version, waitMs);
			if (received.IsErr()) {
				return CloseConnection(received.Error());
			}

			if (received.Value()) {
				return ReadConnectAcknowledge(cleanSession);
			}

			if (Ticks::Elapsed(Now(), since, timeoutMs)) {
				return CloseConnection(ResultStatus::timeout);
			}
		}
	}


	// Checks the first packet, which must be a CONNACK (MQTT 3.2.0-1), and the code of it. It releases the packet.
	ResultStatus ReadConnectAcknowledge(bool cleanSession) {
		const Packet& packet = receiver.GetPacket();
		if (packet.header.type != PacketType::ConnectAcknowledge) {
			return CloseConnection(ResultStatus::protocolError);
		}

		Result<ConnectAcknowledgePacket> acknowledge = ConnectAcknowledgePacket::Decode(version, packet.header.flags, packet.body);
		receiver.Release();
		if (acknowledge.IsErr()) {
			return CloseConnection(acknowledge.Error());
		}

		// The server MUST send Session Present 0 when it accepts a connection with CleanSession 1 (MQTT-3.2.2-1). The breach is a
		// protocol violation (section 4.8).
		if (cleanSession && acknowledge.Value().sessionPresent) {
			return CloseConnection(ResultStatus::protocolError);
		}

		if (acknowledge.Value().code != 0U) {
			return CloseConnection(ConnectReturnStatus(acknowledge.Value().code));
		}

		connected = true;
		return ResultStatus::ok;
	}


	// The status of a refused CONNACK, by its return code (MQTT 3.1.1 section 3.2.2.3, Table 3.1):
	//   1 unacceptable protocol level  -> notSupported
	//   2 identifier rejected          -> invalidParameter
	//   3 server unavailable           -> serviceUnavailable
	//   4 bad user name or password    -> authenticationFailed
	//   5 not authorized               -> authorizationFailed
	//   6 to 255, reserved             -> protocolError
	static ResultStatus ConnectReturnStatus(uint8 code) {
		if (code == static_cast<uint8>(ConnectReturnCode::UnacceptableProtocolVersion)) {
			return ResultStatus::notSupported;
		}

		if (code == static_cast<uint8>(ConnectReturnCode::IdentifierRejected)) {
			return ResultStatus::invalidParameter;
		}

		if (code == static_cast<uint8>(ConnectReturnCode::ServerUnavailable)) {
			return ResultStatus::serviceUnavailable;
		}

		if (code == static_cast<uint8>(ConnectReturnCode::BadUserNameOrPassword)) {
			return ResultStatus::authenticationFailed;
		}

		if (code == static_cast<uint8>(ConnectReturnCode::NotAuthorized)) {
			return ResultStatus::authorizationFailed;
		}

		return ResultStatus::protocolError;
	}


	// The keep-alive of one pass of Poll: the PINGREQ, or the close when the PINGRESP is overdue. The keep-alive time is measured from the
	// last write, and from the PINGREQ while one is outstanding (MQTT 3.1.2.10).
	ResultStatus ServiceKeepAlive(uint32 now) {
		uint32 keepAliveMs = GetKeepAliveMs();
		if (keepAliveMs == 0U) {
			return ResultStatus::ok;
		}

		if (pingOutstanding) {
			if (Ticks::Elapsed(now, pingSentMs, keepAliveMs)) {
				return CloseConnection(ResultStatus::timeout);
			}

			return ResultStatus::ok;
		}

		if (!Ticks::Elapsed(now, lastSendMs, keepAliveMs)) {
			return ResultStatus::ok;
		}

		PingRequestPacket packet;
		Writer writer{ std::span<uint8>(sendBuffer) };
		ResultStatus status = packet.Encode(version, writer);
		if (status != ResultStatus::ok) {
			return CloseConnection(status);
		}

		status = Send(std::span<const uint8>(sendBuffer.data(), writer.GetSize()));
		if (status != ResultStatus::ok) {
			return status;
		}

		pingOutstanding = true;
		pingSentMs = lastSendMs;
		return ResultStatus::ok;
	}


	// The wait of one Receive in Poll: the time left of the poll, cut short at the next keep-alive time. ServiceKeepAlive ran at now, so
	// the keep-alive time is still ahead and the time left is at least 1.
	uint32 WaitTime(uint32 now, uint32 since, uint32 timeoutMs) const {
		uint32 pollLeftMs = timeoutMs - (now - since);
		uint32 keepAliveMs = GetKeepAliveMs();
		if (keepAliveMs == 0U) {
			return pollLeftMs;
		}

		uint32 measuredFrom = pingOutstanding ? pingSentMs : lastSendMs;
		uint32 keepAliveLeftMs = keepAliveMs - (now - measuredFrom);
		return std::min(pollLeftMs, keepAliveLeftMs);
	}


	// Handles one complete packet. A packet that this core does not expect closes the connection. A PUBLISH goes to HandlePublish. A PINGRESP
	// clears the outstanding PINGREQ. A SUBACK or an UNSUBACK is taken by the wait that awaits it (HandleAcknowledgement); with no
	// subscription table, or with nothing awaited, it is a protocol error (MQTT 3.1.1 section 4.8). A PUBACK is taken by
	// HandlePublishAcknowledge when the QoS 1 module is built, and it is a protocol error otherwise.
	ResultStatus HandlePacket(const Packet& packet) {
		if (packet.header.type == PacketType::Publish) {
			return HandlePublish(packet);
		}

		if (packet.header.type == PacketType::PingResponse) {
			Result<PingResponsePacket> response = PingResponsePacket::Decode(version, packet.header.flags, packet.body);
			if (response.IsErr()) {
				return CloseConnection(response.Error());
			}

			pingOutstanding = false;
			return ResultStatus::ok;
		}

		if constexpr (subscriptionCount > 0U) {
			if (packet.header.type == PacketType::SubscribeAcknowledge || packet.header.type == PacketType::UnsubscribeAcknowledge) {
				return HandleAcknowledgement(packet);
			}
		}

		if constexpr (qualityOneBuilt) {
			if (packet.header.type == PacketType::PublishAcknowledge) {
				return HandlePublishAcknowledge(packet);
			}
		}

		return CloseConnection(ResultStatus::protocolError);
	}


	// The SUBACK or UNSUBACK that a wait awaits. It must be the awaited type with the Packet Identifier of the request (MQTT 3.1.1 section
	// 3.8.4, MQTT-3.8.4-2, and section 3.11), and a SUBACK must carry one return code for the one filter sent (MQTT-3.8.4-5). Any other
	// acknowledgement is a protocol error, because nothing awaits it. The return code is kept in the pending record for Subscribe.
	ResultStatus HandleAcknowledgement(const Packet& packet) {
		if (!subscriptions.pending.waiting || packet.header.type != subscriptions.pending.type) {
			return CloseConnection(ResultStatus::protocolError);
		}

		if (packet.header.type == PacketType::SubscribeAcknowledge) {
			Result<SubscribeAcknowledgePacket> acknowledge = SubscribeAcknowledgePacket::Decode(version, packet.header.flags, packet.body);
			if (acknowledge.IsErr()) {
				return CloseConnection(acknowledge.Error());
			}

			if (acknowledge.Value().packetIdentifier != subscriptions.pending.packetIdentifier) {
				return CloseConnection(ResultStatus::protocolError);
			}

			if (acknowledge.Value().returnCodes.size() != 1U) {
				return CloseConnection(ResultStatus::protocolError);
			}

			subscriptions.pending.returnCode = acknowledge.Value().returnCodes[0];
		} else {
			Result<UnsubscribeAcknowledgePacket> acknowledge = UnsubscribeAcknowledgePacket::Decode(version, packet.header.flags, packet.body);
			if (acknowledge.IsErr()) {
				return CloseConnection(acknowledge.Error());
			}

			if (acknowledge.Value().packetIdentifier != subscriptions.pending.packetIdentifier) {
				return CloseConnection(ResultStatus::protocolError);
			}
		}

		subscriptions.pending.arrived = true;
		return ResultStatus::ok;
	}


	// A PUBLISH from the server, at QoS 0, or at QoS 1 when the QoS 1 module is built. The message goes to each active subscription whose filter
	// matches its topic, once per subscription, and when none matches it goes to the catch-all (MQTT 3.1.1 section 3.3.5: where filters overlap,
	// the server may send one copy per matching subscription, and each one is dispatched). The views of the message are valid during the call
	// only: they point into the receive buffer, which the loop releases after this returns.
	//
	// A QoS 2 PUBLISH is refused, because the client never asks for QoS 2, and the server must not send above the granted QoS (MQTT-3.3.5-1).
	// A QoS 1 PUBLISH with the module off is refused the same way, as it was before the module. A QoS 1 PUBLISH with the module built is
	// dispatched even when its DUP flag is set: after the PUBACK, a PUBLISH with the same identifier is a new publication whatever its DUP flag
	// (MQTT 3.1.1 section 4.3.2, MQTT-4.3.2-2), so the duplicate of an at-least-once message is delivered again. The PUBACK follows the dispatch
	// (MQTT-4.3.2-2), and it is not sent when a message handler closed the connection.
	//
	// While the handlers run, dispatching is set, so Subscribe, Unsubscribe, Poll and Connect return busy. Publish is safe: it writes the
	// send buffer, which this path does not use until the PUBACK. Disconnect is safe: it resets the receiver, and the loop reads the closed state
	// and returns before it reads again, and the walk over the subscriptions stops at once, since the close drops them. A close also skips the
	// catch-all.
	ResultStatus HandlePublish(const Packet& packet) {
		Result<PublishPacket> publish = PublishPacket::Decode(version, packet.header.flags, packet.body);
		if (publish.IsErr()) {
			return CloseConnection(publish.Error());
		}

		const PublishPacket& received = publish.Value();
		if (received.quality == QualityOfService::ExactlyOnce) {
			return CloseConnection(ResultStatus::protocolError);
		}

		if constexpr (!qualityOneBuilt) {
			if (received.quality != QualityOfService::AtMostOnce) {
				return CloseConnection(ResultStatus::protocolError);
			}
		}

		uint16 identifier = received.packetIdentifier;
		Message message{ received.topic, received.payload, received.quality, received.retain, received.duplicate };
		bool matched = false;
		dispatching = true;
		if constexpr (subscriptionCount > 0U) {
			for (SlotType& slot : subscriptions.slots) {
				if (!connected) {
					break;
				}

				if (slot.active && Topic::Matches(slot.Filter(), received.topic)) {
					matched = true;
					HandlerType handler = slot.handler;
					handler(message);
				}
			}
		}

		if (connected && !matched && messageHandler) {
			HandlerType handler = messageHandler;
			handler(message);
		}

		dispatching = false;
		if constexpr (qualityOneBuilt) {
			if (received.quality == QualityOfService::AtLeastOnce && connected) {
				return SendAcknowledgement(identifier);
			}
		}

		return ResultStatus::ok;
	}


	// Sends the PUBACK of an incoming QoS 1 PUBLISH, with its Packet Identifier (MQTT 3.1.1 section 3.4, and MQTT-4.3.2-2). It is sent after the
	// dispatch, once the message handlers have accepted the message. A packet that does not encode is a fault of the client, and it closes the
	// connection.
	ResultStatus SendAcknowledgement(uint16 identifier) {
		PublishResponsePacket acknowledgement{ PacketType::PublishAcknowledge, identifier };
		Writer writer{ std::span<uint8>(sendBuffer) };
		ResultStatus status = acknowledgement.Encode(version, writer);
		if (status != ResultStatus::ok) {
			return CloseConnection(status);
		}

		return Send(std::span<const uint8>(sendBuffer.data(), writer.GetSize()));
	}


	// The PUBACK of a QoS 1 PUBLISH that this client sent (MQTT 3.1.1 section 3.4, and section 4.3.2). Its identifier must be one that is in flight:
	// the entry is freed, and the delivery handler is called with ok. A PUBACK for an identifier that is not in flight closes the connection with
	// protocolError. The spec states no rule for that case. The close is the core's rule for an acknowledgement that nothing awaits (MQTT 3.1.1
	// section 4.8, MQTT-4.8.0-1), the same rule that a SUBACK with no SUBSCRIBE waiting follows.
	ResultStatus HandlePublishAcknowledge(const Packet& packet) {
		Result<PublishResponsePacket> acknowledge = PublishResponsePacket::Decode(version, packet.header.type, packet.header.flags, packet.body);
		if (acknowledge.IsErr()) {
			return CloseConnection(acknowledge.Error());
		}

		uint16 identifier = acknowledge.Value().packetIdentifier;
		uint16* entry = outbound.FindIdentifier(identifier);
		if (entry == nullptr) {
			return CloseConnection(ResultStatus::protocolError);
		}

		*entry = 0U;
		NotifyDelivery(identifier, ResultStatus::ok);
		return ResultStatus::ok;
	}


	// Sends one QoS 1 PUBLISH and takes an entry for it (MQTT 3.1.1 section 4.3.2). The entry is looked for first, so a full table returns filled
	// before anything is written. The head is written as Publish writes it, then the payload, and the identifier is taken into the entry only when
	// every write has gone out: a write that fails closes the connection, and the caller has the error, so no delivery report follows for it.
	// The identifier is chosen by TakePacketIdentifier, so it is not one that is in flight (MQTT 3.1.1 section 2.3.1).
	Result<uint16> PublishAtLeastOnce(std::string_view topic, std::span<const uint8> payload, bool retain) {
		uint16* entry = outbound.FindFreeEntry();
		if (entry == nullptr) {
			return ResultStatus::filled;
		}

		uint16 identifier = TakePacketIdentifier();
		PublishPacket packet;
		packet.topic = topic;
		packet.payload = payload;
		packet.quality = QualityOfService::AtLeastOnce;
		packet.retain = retain;
		packet.packetIdentifier = identifier;

		Writer writer{ std::span<uint8>(sendBuffer) };
		ResultStatus status = packet.EncodeHead(version, writer);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = Send(std::span<const uint8>(sendBuffer.data(), writer.GetSize()));
		if (status != ResultStatus::ok) {
			return status;
		}

		if (!payload.empty()) {
			status = Send(payload);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		*entry = identifier;
		return identifier;
	}


	// Calls the delivery handler with an identifier and its status. It runs as a message handler does (see HandlePublish): dispatching is set for the
	// call, so Subscribe, Unsubscribe, Poll, Connect and Flush return busy, and Publish and Disconnect are allowed. The previous value is restored,
	// since a close can come from inside a message handler. The handler is copied first, so a SetDeliveryHandler inside it takes effect later.
	void NotifyDelivery(uint16 identifier, ResultStatus status) {
		if (!outbound.deliveryHandler) {
			return;
		}

		bool previous = dispatching;
		dispatching = true;
		DeliveryHandlerType handler = outbound.deliveryHandler;
		handler(identifier, status);
		dispatching = previous;
	}


	// Frees every entry that is still in flight, and reports each one with noConnection (MQTT 3.1.1 section 4.3.2). It is called by CloseConnection
	// after the connection state is reset, so no PUBACK can arrive for these entries and a Publish from the handler gets noConnection.
	void ReportInFlight() {
		for (uint16& entry : outbound.identifiers) {
			if (entry != 0U) {
				uint16 identifier = entry;
				entry = 0U;
				NotifyDelivery(identifier, ResultStatus::noConnection);
			}
		}
	}


	// The next Packet Identifier, from 1 to 65535: 0 is not a Packet Identifier (MQTT 3.1.1 section 2.3.1). Each PUBLISH at QoS 1, SUBSCRIBE and
	// UNSUBSCRIBE takes one. An identifier that is in flight is skipped, because it is not reused while its exchange is open: it is free after its
	// acknowledgement (MQTT 3.1.1 section 2.3.1, MQTT-2.3.1-2 and MQTT-2.3.1-3). Without the QoS 1 module nothing is in flight, so none is skipped.
	uint16 TakePacketIdentifier() {
		while (true) {
			uint16 identifier = nextPacketIdentifier;
			nextPacketIdentifier = identifier == 0xFFFFU ? static_cast<uint16>(1U) : static_cast<uint16>(identifier + 1U);
			if constexpr (qualityOneBuilt) {
				if (outbound.FindIdentifier(identifier) != nullptr) {
					continue;
				}
			}

			return identifier;
		}
	}
};


}
