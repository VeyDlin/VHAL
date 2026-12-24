#include "TcpInterfaceTestSupport.h"
#include "TcpMemoryTestAccess.h"
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Protocols/Network/TcpIp/TcpSegment.h>
#include <Protocols/Network/TcpIp/TcpSocket.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <array>
#include <cstddef>
#include <span>


// The calls on one port of the listeners, in every order. Each run takes three of the five calls, ListenTcp, AcceptTcp, CloseTcpListener,
// CloseTcp and AbortTcp, in one of the 60 orders of distinct calls, and a client connects before the first call, between each two, or after the
// last one: four places per order, 240 runs. A call on a handle that an earlier call of the run has not given (or that a close has ended) uses
// the handle that the stack would refuse, so that every call is checked. The expected status of each call comes from a model of the listener,
// the waiting connection and the accepted socket; the busy slots are checked after each call against the same model.
//
// The second part is the stale and foreign handles of each call, the listener closed while its connections are half open, established and
// accepted, and the same port opened again at once. A foreign handle is one whose index and generation the stack does not hold: a handle
// is not tied to the interface that gave it (TcpSocket.h), so another interface's handle that matches a live slot is not refused.
using namespace InterfaceTest;


inline constexpr uint16 callPort = 80U;
inline constexpr uint16 clientPort = 40000U;
inline constexpr uint16 otherClientPort = 40001U;
inline constexpr uint16 thirdClientPort = 40002U;
inline constexpr uint32 clientSequence = 5000U;
inline constexpr std::size_t callKinds = 5U;
inline constexpr std::size_t orderLength = 3U;
inline constexpr std::size_t connectPlaces = 4U;


// The five calls on the port.
enum class PortCall : uint8 {
	listen,
	accept,
	closeListener,
	closeSocket,
	abortSocket
};


// The stack of the calls: two connections and two listeners, with the counters, so that the busy slots are read as the test reads them.
inline constexpr auto BuildCallsInterface() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(2U).TcpListeners(2U).Statistics();
}


// Three connections and two listeners: the half-open, established and accepted connections of the closing test live together.
inline constexpr auto BuildCloseInterface() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(3U).TcpListeners(2U);
}


using CallsInterface = TcpIp::Interface<&BuildCallsInterface>;
using CloseInterface = TcpIp::Interface<&BuildCloseInterface>;


// What the model of one run knows: whether the listener is open, whether a connection waits for the application, and whether an accepted
// socket holds a slot (it does until AbortTcp, since a closed socket waits for its peer's FIN).
struct RunModel {
	bool listenerGiven = false;
	bool listenerOpen = false;
	bool connectionWaiting = false;
	bool socketGiven = false;
	bool socketHandleLive = false;
	bool socketHoldsSlot = false;
};


// The state of one run: the handles that the calls have been given, and the model.
struct RunState {
	TcpIp::TcpListener listener;
	TcpIp::TcpSocket socket;
	RunModel model;
};


// The number of slots the model says are busy: a waiting connection and an accepted socket that still holds its slot.
static std::size_t ModelBusy(const RunModel& model) {
	return (model.connectionWaiting ? 1U : 0U) + (model.socketHoldsSlot ? 1U : 0U);
}


// The client connects: its SYN and then its ACK, when the listener is open. Without a listener the SYN gets a RST and nothing waits.
static void ClientConnects(CallsInterface& host, SimulatedLink& link, RunState& state) {
	Endpoint client{ addressB, clientPort };
	bool listening = state.model.listenerOpen;
	std::size_t before = link.SentCount();
	TcpIp::TcpSegment syn = MakeSegment(clientPort, callPort, clientSequence, 0U, tcpSyn, 4000U);
	syn.maximumSegmentSize = 1460U;
	VHAL_CHECK(Deliver(link, PeerSegment(macB, macA, client.address, addressA, syn, 0x0800U)));
	host.Poll();
	if (!listening) {
		VHAL_CHECK(link.SentCount() > before);
		std::size_t answer = LastSentTcpIndex(link);
		VHAL_CHECK((SentFlags(link, answer) & tcpRst) != 0U);
		return;
	}

	uint32 hostSequence = 0U;
	for (std::size_t index = before; index < link.SentCount(); index++) {
		if (SentIsTcp(link, index) && SentFlags(link, index) == static_cast<uint8>(tcpSyn | tcpAck)) {
			hostSequence = SentSequence(link, index);
		}
	}

	VHAL_CHECK(hostSequence != 0U);
	TcpIp::TcpSegment ack = MakeSegment(clientPort, callPort, clientSequence + 1U, hostSequence + 1U, tcpAck, 4000U);
	VHAL_CHECK(Deliver(link, PeerSegment(macB, macA, client.address, addressA, ack, 0x0801U)));
	host.Poll();
	state.model.connectionWaiting = true;
}


// One call on the port, with the status that the model gives it.
static void MakeCall(CallsInterface& host, PortCall call, RunState& state) {
	RunModel& model = state.model;
	switch (call) {
		case PortCall::listen: {
			Result<TcpIp::TcpListener> opened = host.ListenTcp(callPort);
			VHAL_CHECK(opened.IsOk());
			state.listener = opened.Value();
			model.listenerGiven = true;
			model.listenerOpen = true;
			break;
		}
		case PortCall::accept: {
			Result<TcpIp::TcpSocket> accepted = host.AcceptTcp(state.listener);
			if (!model.listenerOpen) {
				VHAL_CHECK_EQ(accepted.Error(), ResultStatus::notExist);
			} else if (model.connectionWaiting) {
				VHAL_CHECK(accepted.IsOk());
				state.socket = accepted.Value();
				model.connectionWaiting = false;
				model.socketGiven = true;
				model.socketHandleLive = true;
				model.socketHoldsSlot = true;
			} else {
				VHAL_CHECK_EQ(accepted.Error(), ResultStatus::timeout);
			}

			break;
		}
		case PortCall::closeListener: {
			ResultStatus status = host.CloseTcpListener(state.listener);
			if (model.listenerOpen) {
				VHAL_CHECK_EQ(status, ResultStatus::ok);
				model.listenerOpen = false;
				model.connectionWaiting = false;
			} else {
				VHAL_CHECK_EQ(status, ResultStatus::notExist);
			}

			break;
		}
		case PortCall::closeSocket: {
			ResultStatus status = host.CloseTcp(state.socket);
			if (model.socketHandleLive) {
				VHAL_CHECK_EQ(status, ResultStatus::ok);
				model.socketHandleLive = false;
			} else {
				VHAL_CHECK_EQ(status, ResultStatus::notExist);
			}

			break;
		}
		case PortCall::abortSocket: {
			ResultStatus status = host.AbortTcp(state.socket);
			if (model.socketHandleLive) {
				VHAL_CHECK_EQ(status, ResultStatus::ok);
				model.socketHandleLive = false;
				model.socketHoldsSlot = false;
			} else {
				VHAL_CHECK_EQ(status, ResultStatus::notExist);
			}

			break;
		}
	}
}


// The order that a number in 0 to 59 names: the first call is the number modulo 5, the second is taken from the four that are left, and the third
// from the three that are left, so that each number of 0 to 59 names one ordered triple of distinct calls.
static void OrderOf(std::size_t number, std::array<PortCall, orderLength>& order) {
	std::array<PortCall, callKinds> pool{ PortCall::listen, PortCall::accept, PortCall::closeListener, PortCall::closeSocket, PortCall::abortSocket };
	std::size_t remaining = callKinds;
	std::size_t rest = number;
	for (std::size_t position = 0U; position < orderLength; position++) {
		std::size_t choice = rest % remaining;
		rest = rest / remaining;
		order[position] = pool[choice];
		for (std::size_t index = choice; index + 1U < remaining; index++) {
			pool[index] = pool[index + 1U];
		}

		remaining--;
	}
}


// One run: the order, and the place of the client's connect (0 before the first call, 1 between the first and the second, 2 between the second
// and the third, 3 after the third).
static void RunOrder(std::size_t orderNumber, std::size_t place) {
	std::array<PortCall, orderLength> order{};
	OrderOf(orderNumber, order);
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	CallsInterface host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	LearnPeer(host, link, Endpoint{ addressB, clientPort }, macB);

	RunState state;
	for (std::size_t position = 0U; position < orderLength; position++) {
		if (place == position) {
			ClientConnects(host, link, state);
		}

		MakeCall(host, order[position], state);
		VHAL_CHECK_EQ(TcpIp::TcpMemoryTestAccess::BusyCount(host), ModelBusy(state.model));
	}

	if (place == connectPlaces - 1U) {
		ClientConnects(host, link, state);
	}

	VHAL_CHECK_EQ(TcpIp::TcpMemoryTestAccess::BusyCount(host), ModelBusy(state.model));
}


// Every order of the three calls, with the client at each of its four places.
static void EveryOrderOfThreeCalls() {
	for (std::size_t orderNumber = 0U; orderNumber < 60U; orderNumber++) {
		for (std::size_t place = 0U; place < connectPlaces; place++) {
			RunOrder(orderNumber, place);
		}
	}
}


// A handle that a close has ended, or one that the interface never gave, refuses every call on it with notExist, and it changes nothing: the
// listener and the socket that are open still work, and the stale handle of a listener is refused even when the port is open again.
static void StaleAndForeignHandles() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	CallsInterface host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);

	Result<TcpIp::TcpListener> first = host.ListenTcp(callPort);
	VHAL_CHECK(first.IsOk());
	TcpIp::TcpListener staleListener = first.Value();
	VHAL_CHECK_EQ(host.CloseTcpListener(staleListener), ResultStatus::ok);
	VHAL_CHECK_EQ(host.CloseTcpListener(staleListener), ResultStatus::notExist);
	VHAL_CHECK_EQ(host.AcceptTcp(staleListener).Error(), ResultStatus::notExist);
	VHAL_CHECK_EQ(host.LocalPortOf(staleListener).Error(), ResultStatus::notExist);

	Result<TcpIp::TcpListener> second = host.ListenTcp(callPort);
	VHAL_CHECK(second.IsOk());
	VHAL_CHECK_EQ(host.AcceptTcp(staleListener).Error(), ResultStatus::notExist);
	VHAL_CHECK_EQ(host.CloseTcpListener(staleListener), ResultStatus::notExist);
	VHAL_CHECK_EQ(host.LocalPortOf(second.Value()).Value(), callPort);

	TcpIp::TcpListener foreignListener;
	foreignListener.index = 5U;
	foreignListener.generation = 1U;
	VHAL_CHECK_EQ(host.AcceptTcp(foreignListener).Error(), ResultStatus::notExist);
	VHAL_CHECK_EQ(host.CloseTcpListener(foreignListener), ResultStatus::notExist);
	VHAL_CHECK_EQ(host.LocalPortOf(foreignListener).Error(), ResultStatus::notExist);
	VHAL_CHECK_EQ(host.AcceptTcp(TcpIp::TcpListener{}).Error(), ResultStatus::notExist);

	// A connection of the second listener, completed and accepted: each call on its handle is refused once the handle is let go.
	TcpIp::TcpSegment syn = MakeSegment(clientPort, callPort, clientSequence, 0U, tcpSyn, 4000U);
	syn.maximumSegmentSize = 1460U;
	VHAL_CHECK(Deliver(link, PeerSegment(macB, macA, addressB, addressA, syn, 0x0900U)));
	host.Poll();
	VHAL_CHECK_EQ(host.AcceptTcp(second.Value()).Error(), ResultStatus::timeout);
	uint32 hostSequence = SentSequence(link, LastSentTcpIndex(link));
	VHAL_CHECK(Deliver(link, PeerFrame(Endpoint{ addressB, clientPort }, macB, macA, addressA, callPort, clientSequence + 1U, hostSequence + 1U, tcpAck, 4000U)));
	host.Poll();
	Result<TcpIp::TcpSocket> accepted = host.AcceptTcp(second.Value());
	VHAL_CHECK(accepted.IsOk());
	TcpIp::TcpSocket socket = accepted.Value();
	VHAL_CHECK_EQ(host.CloseTcp(socket), ResultStatus::ok);
	VHAL_CHECK_EQ(host.CloseTcp(socket), ResultStatus::notExist);
	VHAL_CHECK_EQ(host.AbortTcp(socket), ResultStatus::notExist);
	VHAL_CHECK_EQ(host.StatusOf(socket).Error(), ResultStatus::notExist);
	std::array<uint8, 4U> bytes{};
	VHAL_CHECK_EQ(host.SendTcp(socket, std::span<const uint8>(bytes)).Error(), ResultStatus::notExist);
	VHAL_CHECK_EQ(host.ReceiveTcp(socket, bytes).Error(), ResultStatus::notExist);

	TcpIp::TcpSocket foreignSocket;
	foreignSocket.index = 200U;
	foreignSocket.generation = 1U;
	VHAL_CHECK_EQ(host.CloseTcp(foreignSocket), ResultStatus::notExist);
	VHAL_CHECK_EQ(host.AbortTcp(foreignSocket), ResultStatus::notExist);
	VHAL_CHECK_EQ(host.StatusOf(foreignSocket).Error(), ResultStatus::notExist);
	VHAL_CHECK_EQ(host.CloseTcp(TcpIp::TcpSocket{}), ResultStatus::notExist);
	VHAL_CHECK_EQ(host.AbortTcp(TcpIp::TcpSocket{}), ResultStatus::notExist);
	VHAL_CHECK_EQ(TcpIp::TcpMemoryTestAccess::BusyCount(host), static_cast<std::size_t>(1U));
}


// A segment of a peer with a payload, to the host's port, from the peer's address and MAC.
static TestFrame PeerPayloadFrame(Endpoint peer, uint16 hostPort, uint32 sequence, uint32 acknowledgment, uint8 flags, std::span<const uint8> payload) {
	TcpIp::TcpSegment segment = MakeSegment(peer.port, hostPort, sequence, acknowledgment, flags, 4000U);
	segment.data = payload;
	return PeerSegment(macB, macA, peer.address, addressA, segment, 0x0B00U);
}


// The listener is closed while its connections are in each state: one is half open (its SYN is answered, and the peer has not completed the
// handshake), one is established and waits for the application, and one is accepted and carries data. The close resets the first two, frees
// their slots and the port, and leaves the accepted connection alone: its data still reaches it, and the old handles are refused. Then the same
// port is opened again at once. The stale ACK of the old half-open connection gets a RST, and no connection of the old listener comes back.
static void ListenerClosedWithEveryConnectionState() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	CloseInterface host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	TcpIp::TcpListenerSettings settings;
	settings.backlog = 2U;
	Result<TcpIp::TcpListener> opened = host.ListenTcp(callPort, settings);
	VHAL_CHECK(opened.IsOk());
	TcpIp::TcpListener listener = opened.Value();
	LearnPeer(host, link, Endpoint{ addressB, clientPort }, macB);

	// The accepted connection: a full handshake of the third client, then the application takes it.
	TcpIp::TcpSegment thirdSyn = MakeSegment(thirdClientPort, callPort, clientSequence, 0U, tcpSyn, 4000U);
	thirdSyn.maximumSegmentSize = 1460U;
	VHAL_CHECK(Deliver(link, PeerSegment(macB, macA, addressB, addressA, thirdSyn, 0x0A00U)));
	host.Poll();
	uint32 thirdHostSequence = SentSequence(link, LastSentTcpIndex(link));
	VHAL_CHECK(Deliver(link, PeerFrame(Endpoint{ addressB, thirdClientPort }, macB, macA, addressA, callPort, clientSequence + 1U, thirdHostSequence + 1U, tcpAck, 4000U)));
	host.Poll();
	Result<TcpIp::TcpSocket> accepted = host.AcceptTcp(listener);
	VHAL_CHECK(accepted.IsOk());
	TcpIp::TcpSocket accepting = accepted.Value();

	// The established connection that waits: the second client's handshake, with no application call.
	Endpoint second{ addressB, otherClientPort };
	TcpIp::TcpSegment secondSyn = MakeSegment(otherClientPort, callPort, clientSequence, 0U, tcpSyn, 4000U);
	secondSyn.maximumSegmentSize = 1460U;
	VHAL_CHECK(Deliver(link, PeerSegment(macB, macA, addressB, addressA, secondSyn, 0x0A01U)));
	host.Poll();
	uint32 secondHostSequence = SentSequence(link, LastSentTcpIndex(link));
	VHAL_CHECK(Deliver(link, PeerFrame(second, macB, macA, addressA, callPort, clientSequence + 1U, secondHostSequence + 1U, tcpAck, 4000U)));
	host.Poll();

	// The half-open connection: a SYN that gets its SYN,ACK, and no ACK after it.
	Endpoint halfOpen{ addressB, clientPort };
	TcpIp::TcpSegment halfOpenSyn = MakeSegment(clientPort, callPort, clientSequence, 0U, tcpSyn, 4000U);
	halfOpenSyn.maximumSegmentSize = 1460U;
	VHAL_CHECK(Deliver(link, PeerSegment(macB, macA, addressB, addressA, halfOpenSyn, 0x0A02U)));
	host.Poll();
	uint32 halfOpenHostSequence = SentSequence(link, LastSentTcpIndex(link));
	VHAL_CHECK_EQ(SentAcknowledgment(link, LastSentTcpIndex(link)), clientSequence + 1U);
	VHAL_CHECK_EQ(TcpIp::TcpMemoryTestAccess::BusyCount(host), static_cast<std::size_t>(3U));

	// The accepted connection carries data before the close.
	std::array<uint8, 10U> data{ 1U, 2U, 3U, 4U, 5U, 6U, 7U, 8U, 9U, 10U };
	VHAL_CHECK(Deliver(link, PeerPayloadFrame(Endpoint{ addressB, thirdClientPort }, callPort, clientSequence + 1U, thirdHostSequence + 1U, tcpAck, data)));
	host.Poll();
	std::array<uint8, 16U> received{};
	Result<uint32> got = host.ReceiveTcp(accepting, received);
	VHAL_CHECK(got.IsOk());
	VHAL_CHECK_EQ(got.Value(), 10U);

	std::size_t before = link.SentCount();
	VHAL_CHECK_EQ(host.CloseTcpListener(listener), ResultStatus::ok);
	VHAL_CHECK_EQ(TcpIp::TcpMemoryTestAccess::BusyCount(host), static_cast<std::size_t>(1U));
	int resets = 0;
	for (std::size_t index = before; index < link.SentCount(); index++) {
		if (SentIsTcp(link, index) && (SentFlags(link, index) & tcpRst) != 0U) {
			resets++;
		}
	}

	VHAL_CHECK_EQ(resets, 2);

	// The accepted connection still answers: the peer's next bytes reach it, and it sends.
	std::array<uint8, 4U> more{ 11U, 12U, 13U, 14U };
	VHAL_CHECK(Deliver(link, PeerPayloadFrame(Endpoint{ addressB, thirdClientPort }, callPort, clientSequence + 11U, thirdHostSequence + 1U, tcpAck, more)));
	host.Poll();
	Result<uint32> later = host.ReceiveTcp(accepting, received);
	VHAL_CHECK(later.IsOk());
	VHAL_CHECK_EQ(later.Value(), 4U);
	VHAL_CHECK(host.SendTcp(accepting, std::span<const uint8>(more)).IsOk());
	VHAL_CHECK_EQ(host.AcceptTcp(listener).Error(), ResultStatus::notExist);

	// The same port is opened again at once. The old half-open peer's ACK completes nothing: it gets a RST, and the new listener has no connection.
	Result<TcpIp::TcpListener> reopened = host.ListenTcp(callPort, settings);
	VHAL_CHECK(reopened.IsOk());
	TcpIp::TcpListener newListener = reopened.Value();
	VHAL_CHECK(newListener.generation != listener.generation || newListener.index != listener.index);
	VHAL_CHECK_EQ(host.ListenTcp(callPort, settings).Error(), ResultStatus::addressAlreadyInUse);
	before = link.SentCount();
	VHAL_CHECK(Deliver(link, PeerFrame(halfOpen, macB, macA, addressA, callPort, clientSequence + 1U, halfOpenHostSequence + 1U, tcpAck, 4000U)));
	host.Poll();
	VHAL_CHECK(link.SentCount() > before);
	VHAL_CHECK((SentFlags(link, LastSentTcpIndex(link)) & tcpRst) != 0U);
	VHAL_CHECK_EQ(host.AcceptTcp(newListener).Error(), ResultStatus::timeout);
	VHAL_CHECK_EQ(TcpIp::TcpMemoryTestAccess::BusyCount(host), static_cast<std::size_t>(1U));

	// The old peer of the waiting connection sends after the close: it has no connection on the new listener, and it gets a RST.
	before = link.SentCount();
	VHAL_CHECK(Deliver(link, PeerFrame(second, macB, macA, addressA, callPort, clientSequence + 1U, secondHostSequence + 1U, tcpAck, 4000U)));
	host.Poll();
	VHAL_CHECK((SentFlags(link, LastSentTcpIndex(link)) & tcpRst) != 0U);

	// A new SYN from the old half-open peer opens a connection of the new listener, a new one with its own number.
	TcpIp::TcpSegment again = MakeSegment(clientPort, callPort, clientSequence + 100U, 0U, tcpSyn, 4000U);
	again.maximumSegmentSize = 1460U;
	VHAL_CHECK(Deliver(link, PeerSegment(macB, macA, addressB, addressA, again, 0x0A03U)));
	host.Poll();
	VHAL_CHECK_EQ(SentAcknowledgment(link, LastSentTcpIndex(link)), clientSequence + 101U);
	VHAL_CHECK_EQ(TcpIp::TcpMemoryTestAccess::BusyCount(host), static_cast<std::size_t>(2U));
	VHAL_CHECK_EQ(host.CloseTcpListener(newListener), ResultStatus::ok);
	VHAL_CHECK_EQ(host.AbortTcp(accepting), ResultStatus::ok);
	VHAL_CHECK_EQ(TcpIp::TcpMemoryTestAccess::BusyCount(host), static_cast<std::size_t>(0U));
}


int main() {
	EveryOrderOfThreeCalls();
	StaleAndForeignHandles();
	ListenerClosedWithEveryConnectionState();
	return VhalCheck::Finish("TestTcpListenerCalls");
}
