#include "TcpInterfaceTestSupport.h"
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Protocols/Network/TcpIp/TcpSegment.h>
#include <Protocols/Network/TcpIp/TcpSocket.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <cstddef>
#include <cstdio>
#include <span>


// An address change, ClearAddress and a gateway change, in every state a server connection can be in: a half-open connection, one waiting for
// AcceptTcp, an accepted one, CLOSE-WAIT, FIN-WAIT-1 and a TIME-WAIT entry (the handle let go). An address change (to another address) and
// ClearAddress end every connection with networkDroppedConnection, send nothing for them, and empty the TIME-WAIT table; the listener survives
// and the half-open connections are dropped in silence. A gateway change with the same address changes no connection: the peer's ACK still
// completes a half-open connection after it. The checks are the frames the change sent and the state each handle reports afterwards.
using namespace InterfaceTest;


inline constexpr uint16 stateListenPort = 80U;
inline constexpr uint32 statePeerIsn = 7000U;
inline constexpr Endpoint statePeer{ addressB, 40000U };
inline constexpr Ipv4Address gatewayAlternative(192, 168, 1, 2);


inline constexpr auto BuildStateServer() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(4U).TcpListeners(2U);
}


using StateServer = TcpIp::Interface<&BuildStateServer>;


enum class ServerConnectionState : uint8 {
	halfOpen,
	waitingForAccept,
	accepted,
	closeWait,
	finWait1,
	timeWaitEntry,
};


enum class AddressChange : uint8 {
	addressChange,
	clearAddress,
	gatewayChange,
};


// A segment of the peer to our listening port.
static TestFrame StateSegment(uint32 sequence, uint32 acknowledgment, uint8 flags) {
	return PeerFrame(statePeer, macB, macA, addressA, stateListenPort, sequence, acknowledgment, flags, 4096U);
}


// The frames that the link sent since from, counting the TCP ones.
static std::size_t TcpFramesSince(const SimulatedLink& link, std::size_t from) {
	std::size_t count = 0U;
	for (std::size_t index = from; index < link.SentCount(); index++) {
		if (SentIsTcp(link, index)) {
			count++;
		}
	}

	return count;
}


// True while the table holds an entry for the listening port and the peer: a ConnectTcp to that port is refused with addressAlreadyInUse.
static bool StateEntryHeld(StateServer& host) {
	TcpIp::TcpSocketSettings settings;
	settings.localPort = stateListenPort;
	Result<TcpIp::TcpSocket> opened = host.ConnectTcp(statePeer, settings);
	if (opened.IsErr()) {
		return opened.Error() == ResultStatus::addressAlreadyInUse;
	}

	static_cast<void>(host.CloseTcp(opened.Value()));
	return false;
}


// Builds the state. Out: the accepted handle (empty for the half-open and the waiting states) and our initial sequence number.
static void BuildState(StateServer& host, SimulatedLink& link, TcpIp::TcpListener listener, ServerConnectionState state, TcpIp::TcpSocket& handle, uint32& ourIsn) {
	LearnPeer(host, link, statePeer, macB);
	TcpIp::TcpSegment syn = MakeSegment(statePeer.port, stateListenPort, statePeerIsn, 0U, tcpSyn, 4096U);
	syn.maximumSegmentSize = 1460U;
	VHAL_CHECK(Deliver(link, PeerSegment(macB, macA, statePeer.address, addressA, syn, 0x0800U)));
	host.Poll();
	ourIsn = SentSequence(link, LastSentTcpIndex(link));
	if (state == ServerConnectionState::halfOpen) {
		return;
	}

	VHAL_CHECK(Deliver(link, StateSegment(statePeerIsn + 1U, ourIsn + 1U, tcpAck)));
	host.Poll();
	if (state == ServerConnectionState::waitingForAccept) {
		return;
	}

	Result<TcpIp::TcpSocket> accepted = host.AcceptTcp(listener);
	VHAL_CHECK(accepted.IsOk());
	handle = accepted.Value();
	if (state == ServerConnectionState::accepted) {
		return;
	}

	if (state == ServerConnectionState::closeWait) {
		VHAL_CHECK(Deliver(link, StateSegment(statePeerIsn + 1U, ourIsn + 1U, static_cast<uint8>(tcpFin | tcpAck))));
		host.Poll();
		return;
	}

	VHAL_CHECK_EQ(host.ShutdownTcp(handle), ResultStatus::ok);
	if (state == ServerConnectionState::finWait1) {
		return;
	}

	VHAL_CHECK(Deliver(link, StateSegment(statePeerIsn + 1U, ourIsn + 2U, tcpAck)));
	host.Poll();
	VHAL_CHECK(Deliver(link, StateSegment(statePeerIsn + 1U, ourIsn + 2U, static_cast<uint8>(tcpFin | tcpAck))));
	host.Poll();
	VHAL_CHECK_EQ(host.CloseTcp(handle), ResultStatus::ok);
}


static void ApplyChange(StateServer& host, AddressChange change) {
	switch (change) {
		case AddressChange::addressChange:
			VHAL_CHECK_EQ(host.SetAddress(addressX, netmask24, noAddress), ResultStatus::ok);
			break;
		case AddressChange::clearAddress:
			host.ClearAddress();
			break;
		case AddressChange::gatewayChange:
			VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, gatewayAlternative), ResultStatus::ok);
			break;
	}
}


static const char* ChangeName(AddressChange change) {
	switch (change) {
		case AddressChange::addressChange:
			return "address change";
		case AddressChange::clearAddress:
			return "ClearAddress";
		case AddressChange::gatewayChange:
			return "gateway change";
	}

	return "";
}


static const char* StateName(ServerConnectionState state) {
	switch (state) {
		case ServerConnectionState::halfOpen:
			return "half open";
		case ServerConnectionState::waitingForAccept:
			return "waiting for AcceptTcp";
		case ServerConnectionState::accepted:
			return "accepted";
		case ServerConnectionState::closeWait:
			return "CLOSE-WAIT";
		case ServerConnectionState::finWait1:
			return "FIN-WAIT-1";
		case ServerConnectionState::timeWaitEntry:
			return "TIME-WAIT entry";
	}

	return "";
}


// Runs one state through one change and checks the result.
static void RunStateCase(ServerConnectionState state, AddressChange change) {
	std::printf("%s / %s\n", StateName(state), ChangeName(change));
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	StateServer host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	TcpIp::TcpListener listener = host.ListenTcp(stateListenPort).Value();
	TcpIp::TcpSocket handle{};
	uint32 ourIsn = 0U;
	BuildState(host, link, listener, state, handle, ourIsn);
	// The table is asked only in the entry state: in the others a live connection holds the same four-tuple and refuses the probe.
	const bool entryState = state == ServerConnectionState::timeWaitEntry;
	if (entryState) {
		VHAL_CHECK(StateEntryHeld(host));
	}

	std::size_t from = link.SentCount();
	ApplyChange(host, change);
	const bool dropped = change != AddressChange::gatewayChange;

	if (dropped) {
		VHAL_CHECK_EQ(TcpFramesSince(link, from), 0U);
	}

	if (entryState) {
		if (change == AddressChange::clearAddress) {
			// With no address ConnectTcp cannot run, so the address comes back for the question.
			VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
		}

		VHAL_CHECK_EQ(StateEntryHeld(host), !dropped);
	}

	switch (state) {
		case ServerConnectionState::halfOpen:
		case ServerConnectionState::waitingForAccept: {
			if (dropped) {
				VHAL_CHECK_EQ(host.AcceptTcp(listener).Error(), ResultStatus::timeout);
				VHAL_CHECK(host.LocalPortOf(listener).IsOk());
				break;
			}

			// The peer's ACK still completes the handshake after a gateway change.
			VHAL_CHECK(Deliver(link, StateSegment(statePeerIsn + 1U, ourIsn + 1U, tcpAck)));
			host.Poll();
			VHAL_CHECK(host.AcceptTcp(listener).IsOk());
			break;
		}
		case ServerConnectionState::accepted:
		case ServerConnectionState::closeWait:
		case ServerConnectionState::finWait1: {
			Result<TcpIp::TcpStatus> status = host.StatusOf(handle);
			VHAL_CHECK(status.IsOk());
			if (dropped) {
				VHAL_CHECK(status.Value().state == TcpIp::TcpState::closed);
				VHAL_CHECK(status.Value().error == ResultStatus::networkDroppedConnection);
			} else {
				VHAL_CHECK(status.Value().error == ResultStatus::ok);
				const TcpIp::TcpState expected = state == ServerConnectionState::accepted ? TcpIp::TcpState::established
					: state == ServerConnectionState::closeWait ? TcpIp::TcpState::closeWait
					: TcpIp::TcpState::finWait1;
				VHAL_CHECK(status.Value().state == expected);
			}

			break;
		}
		case ServerConnectionState::timeWaitEntry:
			break;
	}

	VHAL_CHECK(host.LocalPortOf(listener).IsOk());
}


static void AllStates() {
	const ServerConnectionState states[] = {
		ServerConnectionState::halfOpen,
		ServerConnectionState::waitingForAccept,
		ServerConnectionState::accepted,
		ServerConnectionState::closeWait,
		ServerConnectionState::finWait1,
		ServerConnectionState::timeWaitEntry,
	};
	const AddressChange changes[] = {
		AddressChange::addressChange,
		AddressChange::clearAddress,
		AddressChange::gatewayChange,
	};
	for (ServerConnectionState state : states) {
		for (AddressChange change : changes) {
			RunStateCase(state, change);
		}
	}
}


// After an address change the listener is still open on the port, and a SYN to the new address opens a connection on it.
static void ListenerSurvivesAddressChange() {
	std::printf("listener after address change\n");
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	StateServer host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	TcpIp::TcpListener listener = host.ListenTcp(stateListenPort).Value();
	LearnPeer(host, link, statePeer, macB);
	VHAL_CHECK_EQ(host.SetAddress(addressX, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK(host.LocalPortOf(listener).IsOk());
	TcpIp::TcpSegment syn = MakeSegment(statePeer.port, stateListenPort, statePeerIsn, 0U, tcpSyn, 4096U);
	syn.maximumSegmentSize = 1460U;
	std::size_t from = link.SentCount();
	VHAL_CHECK(Deliver(link, PeerSegment(macB, macA, statePeer.address, addressX, syn, 0x0900U)));
	host.Poll();
	VHAL_CHECK_EQ(TcpFramesSince(link, from), 1U);
	VHAL_CHECK_EQ(SentFlags(link, LastSentTcpIndex(link)), static_cast<uint8>(tcpSyn | tcpAck));
}


int main() {
	AllStates();
	ListenerSurvivesAddressChange();
	return VhalCheck::Finish("TestTcpAddressChangeStates");
}
