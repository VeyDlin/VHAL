#pragma once
// The MQTT client core, for MQTT 3.1.1 (sections 3.1, 3.2, 3.3, 3.12 to 3.14, and the rules of 4.1 to 4.4 and 4.8 that they use). It has
// CONNECT and CONNACK, PUBLISH at QoS 0, the keep-alive with PINGREQ and PINGRESP, and DISCONNECT. Subscriptions, QoS 1 and 2, the will
// and the session store come in later parts, with their own builder methods (ClientBuilder.h).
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
// acknowledgement of a packet that this core has not sent (PUBACK, PUBREC, PUBREL, PUBCOMP, SUBACK, UNSUBACK). The PUBLISH at QoS 1 or 2
// is refused for the reason given at Poll.
#include <Protocols/Network/Mqtt/ClientBuilder.h>
#include <Protocols/Network/Mqtt/ConnectPacket.h>
#include <Protocols/Network/Mqtt/Data.h>
#include <Protocols/Network/Mqtt/Packet.h>
#include <Protocols/Network/Mqtt/PacketReceiver.h>
#include <Protocols/Network/Mqtt/PublishPacket.h>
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


private:
	using BuilderType = decltype(build());
	using TransportType = typename BuilderType::TransportType;

	static constexpr BuilderType builder = build();
	static constexpr bool checked = BuilderType::Check();
	static_assert(checked, "MQTT: the client builder was not checked");

	static constexpr ClientSettings settings = builder.GetSettings();
	static constexpr std::size_t maxPacketSize = settings.maxPacketSize;
	static constexpr uint32 writeTimeoutMs = settings.writeTimeoutMs;
	static constexpr uint32 (*clockFunction)() = BuilderType::clockFunction;
	static constexpr ProtocolVersion version = ProtocolVersion::Version311;

	// The transport the client drives. It is not owned: the caller keeps it for the life of the client.
	TransportType& transport;

	// The handler of incoming PUBLISH packets. Empty until SetMessageHandler, and then each message is dropped.
	Callback::Function<void(const Message&)> messageHandler;

	PacketReceiver<maxPacketSize> receiver;
	std::array<uint8, maxPacketSize> sendBuffer{};

	bool connected = false;
	bool pingOutstanding = false;
	uint16 keepAliveSeconds = 0U;

	// The next Packet Identifier (MQTT 3.1.1 section 2.3.1). It starts at 1 and skips 0 when it wraps. The SUBSCRIBE part uses it.
	uint16 nextPacketIdentifier = 1U;

	// The clock time at the end of the last write, and at the PINGREQ that is waiting for its PINGRESP.
	uint32 lastSendMs = 0U;
	uint32 pingSentMs = 0U;


public:
	explicit Client(TransportType& transportRef) : transport(transportRef) {
	}


	// Opens the transport to host and port, sends CONNECT and waits for the CONNACK until options.timeoutMs has passed. It returns:
	//   ok             the server accepted the connection (CONNACK code 0);
	//   busy           the client is already connected; nothing is sent;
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
		if (connected) {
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


	// Receives and handles packets for timeoutMs of the clock, and keeps the keep-alive. Each pass of the loop does, in this order:
	//   1. The keep-alive is serviced at the current time (ServiceKeepAlive): a PINGREQ when the Keep Alive time has passed since the last
	//      write (MQTT 3.1.2.10, MQTT-3.1.2-23), or a close when a PINGRESP is overdue.
	//   2. The wait is the time left of timeoutMs, cut short at the next keep-alive time. Once timeoutMs has passed, the wait is 0, so the
	//      pass takes only what is already readable and does not wait.
	//   3. One Receive reads at most once. A packet that came is handled and released, and the loop goes on at step 1.
	//   4. With no packet and timeoutMs passed, Poll returns ok. Otherwise the loop goes on.
	// So Poll(0) takes what is readable at once and returns, and a keep-alive time that falls exactly at the end of timeoutMs is served before
	// Poll returns.
	//
	// The packets it handles: a PUBLISH at QoS 0 goes to the message handler (MQTT 3.1.1 section 3.3). A PUBLISH at QoS 1 or 2 is a protocol
	// error here, because the core asks for QoS 0 only, and the server must not send a message above the QoS it granted (section 3.8.4,
	// MQTT-3.8.4-6); this core grants no subscription. A PINGRESP clears the outstanding PINGREQ (section 3.12.4). Any other packet is refused
	// as described in the header. A malformed packet (decoder error) and a packet larger than MaxPacketSize (PacketReceiver, outOfRange) also
	// close the connection and return the error.
	//
	// Keep-alive (MQTT 3.1.1 section 3.1.2.10). A Keep Alive of 0 sends no PINGREQ and never closes for inactivity. Otherwise a PINGREQ is sent
	// when the Keep Alive time has passed since the last write, and no further PINGREQ is sent while one is outstanding. A PINGRESP that
	// does not arrive within the Keep Alive time after the PINGREQ closes the connection and returns timeout. The spec says the client SHOULD
	// close the network connection in that case, and it does not give the time, so the Keep Alive time is used.
	//
	// It returns noConnection when the client is not connected, and the error that closed the connection otherwise. A peer close that comes
	// while polling is noConnection.
	ResultStatus Poll(uint32 timeoutMs) {
		if (!connected) {
			return ResultStatus::noConnection;
		}

		uint32 since = Now();
		while (true) {
			uint32 now = Now();
			ResultStatus status = ServiceKeepAlive(now);
			if (status != ResultStatus::ok) {
				return status;
			}

			bool pollPassed = Ticks::Elapsed(now, since, timeoutMs);
			uint32 waitMs = pollPassed ? 0U : WaitTime(now, since, timeoutMs);
			Result<bool> received = receiver.Receive(transport, version, waitMs);
			if (received.IsErr()) {
				return CloseConnection(received.Error());
			}

			if (received.Value()) {
				status = HandlePacket(receiver.GetPacket());
				receiver.Release();
				if (status != ResultStatus::ok) {
					return status;
				}

				continue;
			}

			if (pollPassed) {
				return ResultStatus::ok;
			}
		}
	}


	// Sets the handler of the incoming PUBLISH packets. It is the catch-all: each message goes to it, and the topic filters come in a later
	// part. Without a handler, a message is dropped. An empty Callback::Function removes the handler.
	void SetMessageHandler(Callback::Function<void(const Message&)> handler) {
		messageHandler = handler;
	}


	// Sends DISCONNECT (MQTT 3.1.1 section 3.14), then closes the transport and resets the receiver. After sending DISCONNECT the client
	// MUST close the network connection (section 3.14.4, MQTT-3.14.4-1), so the close happens whether or not the write succeeded. It returns
	// noConnection when the client is not connected, and the write's error otherwise.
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


	// Closes the transport, drops the connection state and the receive buffer, and returns the reason. Every path that ends the connection
	// goes through it.
	ResultStatus CloseConnection(ResultStatus reason) {
		transport.Close();
		connected = false;
		pingOutstanding = false;
		receiver.Reset();
		return reason;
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


	// Handles one complete packet. A packet that this core does not expect closes the connection.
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

		return CloseConnection(ResultStatus::protocolError);
	}


	// A PUBLISH from the server. At QoS 0 the message goes to the handler, with views that are valid during the call only.
	ResultStatus HandlePublish(const Packet& packet) {
		Result<PublishPacket> publish = PublishPacket::Decode(version, packet.header.flags, packet.body);
		if (publish.IsErr()) {
			return CloseConnection(publish.Error());
		}

		const PublishPacket& received = publish.Value();
		if (received.quality != QualityOfService::AtMostOnce) {
			return CloseConnection(ResultStatus::protocolError);
		}

		if (messageHandler) {
			Message message{ received.topic, received.payload, received.quality, received.retain, received.duplicate };
			messageHandler(message);
		}

		return ResultStatus::ok;
	}


	// The next Packet Identifier, from 1 to 65535: 0 is not a Packet Identifier (MQTT 3.1.1 section 2.3.1). The SUBSCRIBE part uses it.
	uint16 TakePacketIdentifier() {
		uint16 identifier = nextPacketIdentifier;
		nextPacketIdentifier = identifier == 0xFFFFU ? static_cast<uint16>(1U) : static_cast<uint16>(identifier + 1U);
		return identifier;
	}
};


}
