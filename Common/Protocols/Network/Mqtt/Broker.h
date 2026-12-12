#pragma once
// The MQTT broker core, for MQTT 3.1.1 (sections 3.1, 3.2, 3.12 to 3.14, and the rules of 3.1.4 and 4.8 that they use). This part
// accepts connections, runs the CONNECT handshake, serves the keep-alive, answers PINGREQ, and closes on DISCONNECT. It does not route
// messages: PUBLISH, SUBSCRIBE and UNSUBSCRIBE close the connection until the subscriptions part replaces HandleNotYetSupported.
//
// The broker is built by BrokerBuilder, as Broker<+[] { return Mqtt::BrokerBuilder().Listener<L>().Clock<&fn>().MaxClients(4U); }>. Nothing
// is allocated and no exception is thrown. The broker has one slot per client: the connection, a PacketReceiver of MaxPacketSize bytes, the
// state, the Client Identifier in fixed storage, the Keep Alive and the times of the accept and of the last packet. All slots share one
// send buffer, since one task drives the broker. The broker is not thread-safe, and it has no task of its own: one task calls Poll.
//
// The listener is the Mqtt::Listener concept of Listener.h, and the connections are the Mqtt::Connection concept of Transport.h. Every
// call goes through the type's own members, with no virtual call. The destructor does not close the connections: call Close() first.
//
// Poll(timeoutMs) runs passes until timeoutMs has passed on the clock. Each pass does this, in order:
//   1. Accept. When a slot is free, the listener's Accept is called once, with the idle wait below. With every slot taken, Accept is not
//      called. A connection that comes is put in a free slot, in the state "waiting for CONNECT", and its accept time is kept.
//   2. Receive. Each occupied slot is read once with timeout 0 (PacketReceiver, one read at most). A complete packet is handled (below),
//      and then released. With no free slot, the first occupied slot's Receive takes the idle wait instead, so the first read waits.
//   3. Timers. A slot still waiting for CONNECT past ConnectTimeout is closed. A connected slot whose keep-alive has run out is closed.
//   4. The pass reports whether it handled anything (a connection, a packet, or a close). An idle pass sets the next pass to wait:
//      its Accept (or its first Receive, when no slot is free) waits min(time left, IdleWait) ms. So an idle broker waits on its listener
//      or connection rather than spinning. A busy pass waits for nothing. The first pass of each Poll waits only when the previous pass
//      was idle, so Poll(0) makes exactly one pass and does not wait.
//   Poll returns ok when timeoutMs has passed. A listener error other than timeout and busy (for example noConnection, when the listener is
//   closed) is returned at the end of the pass that saw it. Errors of one client are never returned: they close that client's connection.
//
// The CONNECT handshake (MQTT 3.1.1 section 3.1, and 3.1.4 for the order of the checks). The first packet of a connection must be CONNECT:
//   - Any other first packet closes the connection with no CONNACK (MQTT-3.1.0-1, section 4.8).
//   - A malformed CONNECT, a wrong protocol name, or a reserved flag closes the connection with no CONNACK (MQTT-3.1.4-1, section 4.8).
//   - A protocol level other than 4 is answered with CONNACK 0x01 and the connection is closed (MQTT-3.1.2-2).
//   - An empty Client Identifier with Clean Session 0 is answered with CONNACK 0x02 and the connection is closed (MQTT-3.1.3-8).
//   - An empty Client Identifier with Clean Session 1 gets an identifier assigned by the broker (MQTT-3.1.3-6, MQTT-3.1.3-7). The scheme is
//     given at AssignIdentifier. The new client is then served as if it had sent that identifier.
//   - A Client Identifier longer than MaxClientIdentifierLength is answered with CONNACK 0x02 and the connection is closed (MQTT-3.1.3-9).
//     The default of 23 bytes is the minimum a server MUST allow (MQTT-3.1.3-5), and the builder refuses a smaller maximum.
//   - A CONNECT whose identifier is already held by a connected client closes that client's connection first, then the new one is
//     accepted (MQTT-3.1.4-2). The closed client gets no packet. The takeover is not counted in Statistics.
//   - A valid CONNECT is answered with CONNACK 0x00 (MQTT-3.1.4-4). Session Present is 0 in this part (see below).
//   - A second CONNECT on a connected client is a protocol violation, and the connection is closed (MQTT-3.1.0-2).
//   - Authentication is not yet built: every user name and password is accepted (section 3.1.4, step 3, which is optional). The will is
//     parsed, so a malformed one is refused, and it is then ignored: no will is published when a connection ends (the will is a later part).
//
// Session Present is 0 for every accepted connection in this part (section 3.2.2.2). The server sets it to 1 only when it has stored session
// state for the client ID (MQTT-3.2.2-2 and MQTT-3.2.2-3). This broker stores none: the session store is a later module. So with Clean
// Session 0 the spec's answer is 0 too, since the server has no stored session state to report. The client rule MQTT-3.2.2-1 is checked
// by the client, which refuses Session Present with Clean Session 1.
//
// The identifier that is assigned (AssignIdentifier): the text "auto-" followed by the decimal number of a counter that starts at 1 and is
// increased by one for each try. A try whose text is the identifier of a connected client is skipped, and the next number is tried. The
// counter is deterministic and uses no randomness. Two clients with a zero-byte identifier therefore get "auto-1" and "auto-2", and they
// are unique among the connected clients. A client that later connects with an assigned text takes over, as any duplicate does.
// The text is at most 15 bytes ("auto-" and ten digits), within the 23-byte minimum.
//
// The keep-alive (MQTT 3.1.2.10). A Keep Alive of K seconds, with K above 0, closes the connection when no packet has arrived for 1.5 times
// K seconds (MQTT-3.1.2-24). The time is measured from the last complete packet received, and a PINGREQ counts as one. A Keep Alive of 0
// turns the keep-alive off, so the connection is not closed for inactivity. A PINGREQ is answered with a PINGRESP (section 3.12.4).
// A DISCONNECT (section 3.14.4) closes the connection, and nothing is sent. A DISCONNECT with a malformed body is a protocol error.
//
// The connect timeout (section 3.1.4, step 1). A connection that has not sent CONNECT within ConnectTimeout is closed. The spec says
// "a reasonable amount of time" and gives no number, so the default of 10 seconds is the broker's choice.
//
// Packets a server must never receive close the connection (section 4.8, MQTT-4.8.0-1). These are CONNECT after the first packet, CONNACK,
// PINGRESP, SUBACK and UNSUBACK. Their direction is server to client in the table of section 2.2.1 (Table 2.1). A packet of any other type
// that a client may send, PUBLISH, its acknowledgements, SUBSCRIBE and UNSUBSCRIBE, is for the subscriptions part. This part closes the
// connection on it, and counts it as a protocol error.
//
// Errors close the connection of the client that caused them, and the other clients stay connected. These close it: a malformed packet
// (decoder error, or a fixed header that the flags table refuses), a packet larger than MaxPacketSize (PacketReceiver, outOfRange), a read
// error, a peer close (noConnection), a write error or write timeout, and a timer that has run out. Each close is counted in Statistics.
//
// Statistics (GetStatistics) counts each outcome once:
//   accepted                a CONNECT that got CONNACK 0x00
//   refused                 a CONNECT that got a non-zero CONNACK, and was closed
//   closedByProtocolError   a protocol violation, a malformed or oversize packet, a packet that is not handled yet
//   closedByTimeout         the connect timeout, or the keep-alive timeout
//   closedByPeer            the peer closed the connection (noConnection on read)
//   closedByTransportError  a read error other than the above, or a write that failed
// A DISCONNECT, the takeover of a duplicate identifier and Close() are not errors, and are not counted.
#include <Protocols/Network/Mqtt/BrokerBuilder.h>
#include <Protocols/Network/Mqtt/ConnectPacket.h>
#include <Protocols/Network/Mqtt/Data.h>
#include <Protocols/Network/Mqtt/Listener.h>
#include <Protocols/Network/Mqtt/Packet.h>
#include <Protocols/Network/Mqtt/PacketReceiver.h>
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
#include <utility>


namespace Mqtt {


template <auto build>
class Broker {
public:
	// The counts of the outcomes of the connections. Each close is counted once, as the comment of the file gives.
	struct Statistics {
		uint32 accepted = 0U;
		uint32 refused = 0U;
		uint32 closedByProtocolError = 0U;
		uint32 closedByTimeout = 0U;
		uint32 closedByPeer = 0U;
		uint32 closedByTransportError = 0U;
	};


private:
	using BuilderType = decltype(build());
	using ListenerType = typename BuilderType::ListenerType;
	using ConnectionType = typename ListenerType::ConnectionType;

	static constexpr BuilderType builder = build();
	static constexpr bool checked = BuilderType::Check();
	static_assert(checked, "MQTT: the broker builder was not checked");

	static constexpr BrokerSettings settings = builder.GetSettings();
	static constexpr std::size_t maxClients = settings.maxClients;
	static constexpr std::size_t maxPacketSize = settings.maxPacketSize;
	static constexpr std::size_t maxClientIdentifierLength = settings.maxClientIdentifierLength;
	static constexpr uint32 writeTimeoutMs = settings.writeTimeoutMs;
	static constexpr uint32 connectTimeoutMs = settings.connectTimeoutMs;
	static constexpr uint32 idleWaitMs = settings.idleWaitMs;
	static constexpr uint32 (*clockFunction)() = BuilderType::clockFunction;
	static constexpr ProtocolVersion version = ProtocolVersion::Version311;

	// Where a slot is in its life. A free slot holds nothing.
	enum class SlotState : uint8 {
		free,
		waitingForConnect,
		connected
	};


	// Why a connection is closed. Each cause is counted in Statistics, except quiet.
	enum class CloseCause : uint8 {
		refused,
		protocolError,
		timeout,
		peer,
		transportError,
		quiet
	};


	struct Slot {
		std::optional<ConnectionType> connection;
		PacketReceiver<maxPacketSize> receiver;
		SlotState state = SlotState::free;
		std::array<char, maxClientIdentifierLength> identifier{};
		std::size_t identifierLength = 0U;
		uint16 keepAliveSeconds = 0U;

		// The clock time when the connection was accepted, and when its last complete packet arrived. Both are checked with wrap-safe
		// differences (Ticks.h).
		uint32 acceptedMs = 0U;
		uint32 lastReceiveMs = 0U;
	};


	ListenerType& listener;
	std::array<Slot, maxClients> slots{};
	std::array<uint8, maxPacketSize> sendBuffer{};
	Statistics statistics{};

	// The counter of the assigned identifiers (AssignIdentifier). It starts at 1.
	uint32 nextAssignedNumber = 1U;

	// True when the last pass handled nothing, so the next pass waits (see the comment of Poll).
	bool idle = false;


public:
	explicit Broker(ListenerType& listenerRef) : listener(listenerRef) {
	}


	// Serves the clients for timeoutMs of the clock. See the comment of the file for the passes and the idle wait. It returns ok when
	// timeoutMs has passed, or the listener's error (other than timeout and busy) when the listener fails.
	ResultStatus Poll(uint32 timeoutMs) {
		uint32 since = Now();
		while (true) {
			uint32 now = Now();
			uint32 leftMs = Ticks::Elapsed(now, since, timeoutMs) ? 0U : timeoutMs - (now - since);
			uint32 waitMs = idle ? std::min(leftMs, idleWaitMs) : 0U;
			ResultStatus status = RunPass(waitMs);
			if (status != ResultStatus::ok) {
				return status;
			}

			if (Ticks::Elapsed(Now(), since, timeoutMs)) {
				return ResultStatus::ok;
			}
		}
	}


	// The number of clients that are connected: a slot that waits for its CONNECT is not a client yet.
	std::size_t GetClientCount() const {
		std::size_t count = 0U;
		for (const Slot& slot : slots) {
			if (slot.state == SlotState::connected) {
				count++;
			}
		}

		return count;
	}


	Statistics GetStatistics() const {
		return statistics;
	}


	// Closes every connection and the listener. The connections are closed without a packet, as a DISCONNECT would close them.
	void Close() {
		for (std::size_t index = 0U; index < maxClients; index++) {
			if (slots[index].state != SlotState::free) {
				CloseSlot(index, CloseCause::quiet);
			}
		}

		listener.Close();
	}


private:
	// The clock. Every time check takes the wrap-safe difference of two of its values (Ticks.h).
	static uint32 Now() {
		return clockFunction();
	}


	// One pass of Poll: accept, receive from each slot, then the timers. It returns the listener's error, if it has one.
	ResultStatus RunPass(uint32 waitMs) {
		bool handled = false;
		uint32 receiveWaitMs = 0U;
		ResultStatus listenerStatus = ResultStatus::ok;

		std::size_t freeIndex = FindFreeSlot();
		if (freeIndex < maxClients) {
			Result<ConnectionType> accepted = listener.Accept(waitMs);
			if (accepted.IsOk()) {
				StartSlot(freeIndex, std::move(accepted.Value()));
				handled = true;
			} else if (accepted.Error() == ResultStatus::busy) {
				// Busy returns at once, so the idle wait is not used yet: the first Receive takes it.
				receiveWaitMs = waitMs;
			} else if (accepted.Error() != ResultStatus::timeout) {
				listenerStatus = accepted.Error();
			}
		} else {
			receiveWaitMs = waitMs;
		}

		for (std::size_t index = 0U; index < maxClients; index++) {
			if (slots[index].state == SlotState::free) {
				continue;
			}

			uint32 slotWaitMs = receiveWaitMs;
			receiveWaitMs = 0U;
			if (ReceiveFromSlot(index, slotWaitMs)) {
				handled = true;
			}
		}

		uint32 now = Now();
		for (std::size_t index = 0U; index < maxClients; index++) {
			if (slots[index].state != SlotState::free && IsTimedOut(index, now)) {
				CloseSlot(index, CloseCause::timeout);
				handled = true;
			}
		}

		idle = !handled;
		return listenerStatus;
	}


	// The first free slot, or maxClients when every slot is taken.
	std::size_t FindFreeSlot() const {
		for (std::size_t index = 0U; index < maxClients; index++) {
			if (slots[index].state == SlotState::free) {
				return index;
			}
		}

		return maxClients;
	}


	// Puts an accepted connection in a free slot. The receiver starts empty, and the times are the time of the accept.
	void StartSlot(std::size_t index, ConnectionType&& connection) {
		Slot& slot = slots[index];
		slot.connection.emplace(std::move(connection));
		slot.receiver.Reset();
		slot.state = SlotState::waitingForConnect;
		slot.identifierLength = 0U;
		slot.keepAliveSeconds = 0U;
		slot.acceptedMs = Now();
		slot.lastReceiveMs = slot.acceptedMs;
	}


	// Reads at most once from a slot and handles the packet that comes. It returns true when the slot did something (a packet, or an error
	// that closed it). The packet is released after it is handled, so the next packet can follow it in the buffer.
	bool ReceiveFromSlot(std::size_t index, uint32 waitMs) {
		Slot& slot = slots[index];
		Result<bool> received = slot.receiver.Receive(*slot.connection, version, waitMs);
		if (received.IsErr()) {
			CloseSlot(index, MapReceiveError(received.Error()));
			return true;
		}

		if (!received.Value()) {
			return false;
		}

		HandleReceivedPacket(index);
		slots[index].receiver.Release();
		return true;
	}


	// Maps the error of a receive to the cause of the close. The receiver's refusals are protocol errors, and a peer close is noConnection.
	static CloseCause MapReceiveError(ResultStatus status) {
		if (status == ResultStatus::noConnection) {
			return CloseCause::peer;
		}

		if (status == ResultStatus::timeout) {
			return CloseCause::timeout;
		}

		if (status == ResultStatus::protocolError || status == ResultStatus::invalidData || status == ResultStatus::outOfRange) {
			return CloseCause::protocolError;
		}

		return CloseCause::transportError;
	}


	// True when the slot's timer has run out: the connect timeout for a slot that waits for CONNECT, and 1.5 times the Keep Alive after the
	// last packet for a connected slot (MQTT 3.1.2.10, MQTT-3.1.2-24). The keep-alive is at its exact time: Elapsed holds at that instant.
	bool IsTimedOut(std::size_t index, uint32 now) const {
		const Slot& slot = slots[index];
		if (slot.state == SlotState::waitingForConnect) {
			return Ticks::Elapsed(now, slot.acceptedMs, connectTimeoutMs);
		}

		if (slot.keepAliveSeconds == 0U) {
			return false;
		}

		uint32 keepAliveMs = static_cast<uint32>(slot.keepAliveSeconds) * 1500U;
		return Ticks::Elapsed(now, slot.lastReceiveMs, keepAliveMs);
	}


	// Handles one complete packet of a slot. The packet is held by the receiver until the caller releases it. The time of the last packet is
	// set first, so a PINGREQ and every other packet count for the keep-alive.
	void HandleReceivedPacket(std::size_t index) {
		slots[index].lastReceiveMs = Now();
		if (slots[index].state == SlotState::waitingForConnect) {
			HandleConnectPacket(index);
		} else {
			HandleConnectedPacket(index);
		}
	}


	// The first packet of a connection, which must be CONNECT (MQTT-3.1.0-1). The checks run in the order of section 3.1.4. A refused
	// CONNECT is answered with its CONNACK and closed, and no later packet is processed (MQTT-3.1.4-5).
	void HandleConnectPacket(std::size_t index) {
		const Packet& packet = slots[index].receiver.GetPacket();
		if (packet.header.type != PacketType::Connect) {
			CloseSlot(index, CloseCause::protocolError);
			return;
		}

		Result<ConnectPacket> decoded = ConnectPacket::Decode(packet.header.flags, packet.body);
		if (decoded.IsErr()) {
			// The decoder returns notSupported only for a protocol level other than 4, and the server answers that one with 0x01 (MQTT-3.1.2-2).
			// Any other error is a malformed CONNECT, which the server closes without a CONNACK (MQTT-3.1.4-1).
			if (decoded.Error() == ResultStatus::notSupported) {
				RefuseConnection(index, ConnectReturnCode::UnacceptableProtocolVersion);
				return;
			}

			CloseSlot(index, CloseCause::protocolError);
			return;
		}

		// The fields of the CONNECT are views into the receive buffer. They are copied, or used, before the packet is released.
		ConnectPacket connect = decoded.Value();
		if (connect.clientIdentifier.empty()) {
			if (!connect.cleanSession) {
				RefuseConnection(index, ConnectReturnCode::IdentifierRejected);
				return;
			}

			AssignIdentifier(index);
		} else if (connect.clientIdentifier.size() > maxClientIdentifierLength) {
			RefuseConnection(index, ConnectReturnCode::IdentifierRejected);
			return;
		} else {
			CopyIdentifier(index, connect.clientIdentifier);
		}

		// The client that holds the identifier is closed before the CONNACK (MQTT-3.1.4-2). Its close is not an error, so it is not counted.
		CloseOlderConnection(index);

		ResultStatus status = SendConnectAcknowledge(index, false, ConnectReturnCode::Accepted);
		if (status != ResultStatus::ok) {
			CloseSlot(index, CloseCause::transportError);
			return;
		}

		Slot& slot = slots[index];
		slot.state = SlotState::connected;
		slot.keepAliveSeconds = connect.keepAliveSeconds;
		statistics.accepted++;
	}


	// Sends a CONNACK that refuses the connection, then closes it. The status of the write does not change the close: the connection is closed
	// either way, and it is counted as refused.
	void RefuseConnection(std::size_t index, ConnectReturnCode code) {
		SendConnectAcknowledge(index, false, code);
		CloseSlot(index, CloseCause::refused);
	}


	// Writes a CONNACK with the Session Present flag and the return code given. The packet is encoded in the shared send buffer.
	ResultStatus SendConnectAcknowledge(std::size_t index, bool sessionPresent, ConnectReturnCode code) {
		ConnectAcknowledgePacket packet;
		packet.sessionPresent = sessionPresent;
		packet.code = static_cast<uint8>(code);
		Writer writer{ std::span<uint8>(sendBuffer) };
		ResultStatus status = packet.Encode(version, writer);
		if (status != ResultStatus::ok) {
			return status;
		}

		return Send(index, std::span<const uint8>(sendBuffer.data(), writer.GetSize()));
	}


	// Writes bytes to a slot's connection within writeTimeoutMs. The caller closes the slot on a failure.
	ResultStatus Send(std::size_t index, std::span<const uint8> bytes) {
		return slots[index].connection->Write(bytes, writeTimeoutMs);
	}


	// Handles a packet of a connected slot.
	void HandleConnectedPacket(std::size_t index) {
		PacketType type = slots[index].receiver.GetPacket().header.type;
		if (type == PacketType::PingRequest) {
			HandlePingRequest(index);
		} else if (type == PacketType::Disconnect) {
			HandleDisconnect(index);
		} else if (IsNeverReceivedByServer(type)) {
			CloseSlot(index, CloseCause::protocolError);
		} else {
			HandleNotYetSupported(index);
		}
	}


	// The packets that a server must never receive: a second CONNECT (MQTT-3.1.0-2), and the packets that only a server sends (CONNACK,
	// PINGRESP, SUBACK and UNSUBACK; section 2.2.1, Table 2.1). A packet of this kind is a protocol violation (section 4.8, MQTT-4.8.0-1).
	static bool IsNeverReceivedByServer(PacketType type) {
		return type == PacketType::Connect || type == PacketType::ConnectAcknowledge || type == PacketType::PingResponse ||
			type == PacketType::SubscribeAcknowledge || type == PacketType::UnsubscribeAcknowledge;
	}


	// A PINGREQ is answered with a PINGRESP (section 3.12.4). A malformed PINGREQ is a protocol error.
	void HandlePingRequest(std::size_t index) {
		const Packet& packet = slots[index].receiver.GetPacket();
		Result<PingRequestPacket> request = PingRequestPacket::Decode(version, packet.header.flags, packet.body);
		if (request.IsErr()) {
			CloseSlot(index, CloseCause::protocolError);
			return;
		}

		PingResponsePacket response;
		Writer writer{ std::span<uint8>(sendBuffer) };
		ResultStatus status = response.Encode(version, writer);
		if (status == ResultStatus::ok) {
			status = Send(index, std::span<const uint8>(sendBuffer.data(), writer.GetSize()));
		}

		if (status != ResultStatus::ok) {
			CloseSlot(index, CloseCause::transportError);
		}
	}


	// A DISCONNECT closes the connection, and nothing is sent (section 3.14.4). A malformed DISCONNECT is a protocol error.
	void HandleDisconnect(std::size_t index) {
		const Packet& packet = slots[index].receiver.GetPacket();
		Result<DisconnectPacket> disconnect = DisconnectPacket::Decode(version, packet.header.flags, packet.body);
		if (disconnect.IsErr()) {
			CloseSlot(index, CloseCause::protocolError);
			return;
		}

		CloseSlot(index, CloseCause::quiet);
	}


	// PUBLISH, its acknowledgements, SUBSCRIBE and UNSUBSCRIBE go here. The subscriptions part replaces this function: until then, the
	// connection is closed on any of these packets, and it is counted as a protocol error.
	void HandleNotYetSupported(std::size_t index) {
		CloseSlot(index, CloseCause::protocolError);
	}


	// Assigns a Client Identifier to a slot with an empty one (MQTT-3.1.3-6). The text is "auto-" and the decimal counter, which starts at 1.
	// A number whose text a connected client already holds is skipped. The counter is deterministic, so the same sequence of connections gives
	// the same identifiers.
	void AssignIdentifier(std::size_t index) {
		Slot& slot = slots[index];
		while (true) {
			slot.identifierLength = WriteAssignedIdentifier(slot.identifier, nextAssignedNumber);
			nextAssignedNumber++;
			if (!IsConnectedIdentifier(IdentifierOf(index))) {
				return;
			}
		}
	}


	// Writes "auto-" and the decimal digits of number into target, and returns the length. The longest text is "auto-" and ten digits,
	// 15 bytes, which fits in the 23 bytes that the builder requires.
	static std::size_t WriteAssignedIdentifier(std::array<char, maxClientIdentifierLength>& target, uint32 number) {
		constexpr std::string_view prefix = "auto-";
		std::array<char, 10U> digits{};
		std::size_t digitCount = 0U;
		uint32 rest = number;
		do {
			digits[digitCount] = static_cast<char>(static_cast<uint32>('0') + (rest % 10U));
			rest /= 10U;
			digitCount++;
		} while (rest != 0U);

		std::copy(prefix.begin(), prefix.end(), target.begin());
		std::size_t length = prefix.size();
		for (std::size_t position = digitCount; position > 0U; position--) {
			target[length] = digits[position - 1U];
			length++;
		}

		return length;
	}


	// Copies a Client Identifier into a slot's fixed storage. The length is checked by the caller against MaxClientIdentifierLength.
	void CopyIdentifier(std::size_t index, std::string_view identifier) {
		Slot& slot = slots[index];
		std::copy(identifier.begin(), identifier.end(), slot.identifier.begin());
		slot.identifierLength = identifier.size();
	}


	// The Client Identifier of a slot, as a view into its storage.
	std::string_view IdentifierOf(std::size_t index) const {
		return std::string_view(slots[index].identifier.data(), slots[index].identifierLength);
	}


	// True when a connected client holds the identifier.
	bool IsConnectedIdentifier(std::string_view identifier) const {
		for (std::size_t index = 0U; index < maxClients; index++) {
			if (slots[index].state == SlotState::connected && IdentifierOf(index) == identifier) {
				return true;
			}
		}

		return false;
	}


	// Closes the connected client, other than the slot at index, that holds the same identifier as the slot at index (MQTT-3.1.4-2).
	void CloseOlderConnection(std::size_t index) {
		for (std::size_t other = 0U; other < maxClients; other++) {
			if (other != index && slots[other].state == SlotState::connected && IdentifierOf(other) == IdentifierOf(index)) {
				CloseSlot(other, CloseCause::quiet);
			}
		}
	}


	// Closes a slot's connection and frees the slot. The cause is counted, as Statistics gives it.
	void CloseSlot(std::size_t index, CloseCause cause) {
		Slot& slot = slots[index];
		if (slot.connection.has_value()) {
			slot.connection->Close();
			slot.connection.reset();
		}

		slot.receiver.Reset();
		slot.state = SlotState::free;
		slot.identifierLength = 0U;
		slot.keepAliveSeconds = 0U;
		CountClose(cause);
	}


	void CountClose(CloseCause cause) {
		if (cause == CloseCause::refused) {
			statistics.refused++;
		} else if (cause == CloseCause::protocolError) {
			statistics.closedByProtocolError++;
		} else if (cause == CloseCause::timeout) {
			statistics.closedByTimeout++;
		} else if (cause == CloseCause::peer) {
			statistics.closedByPeer++;
		} else if (cause == CloseCause::transportError) {
			statistics.closedByTransportError++;
		}
	}
};


}
