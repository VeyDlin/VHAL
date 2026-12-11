#include "RequestsMotor.h"
#include "RestartableStack.h"
#include "SimCheck.h"
#include "../../BLE/.test/FakeBLEAdapter.h"
#include <Protocols/VUB/Builder.h>
#include <Protocols/VUB/Framing/Cobs.h>
#include <Protocols/VUB/Layer/Reliable.h>
#include <Protocols/VUB/Link/BleLink.h>
#include <Protocols/VUB/LinkTraits.h>
#include <Protocols/VUB/Requests.h>
#include <Protocols/VUB/Stack.h>
#include <Protocols/VUB/Transform/Crc.h>
#include <Utilities/Checksum/CRC/Preset/Crc16Modbus.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>


// The restart of the peer on a fall of a link whose connections are peers (LinkTraits::ConnectionIsPeer). Two stacks, a requester (near) and a
// responder (far), run Requests over Reliable, CRC and COBS, on the two ends of one fake BLE connection. A fall is a disconnect of both ends,
// and a return is a new connection with both ends subscribed. The clock is in microseconds, and a round is one millisecond.


constexpr BLEAdapter::ConnectionHandle bleConnection = 1;


inline uint32 restartNowUs = 0;


inline uint32 RestartClockUs() {
	return restartNowUs;
}


// The link of the chains: the BLE link, which declares ConnectionIsPeer.
using PeerLink = VUB::BleLink<128, 128>;


// The same link without the trait: a fall keeps the peer's session, as the BLE link did before the trait existed.
class PlainLink : public VUB::BleLink<128, 128> {
public:
	using VUB::BleLink<128, 128>::BleLink;


	static constexpr VUB::LinkTraits traits = VUB::LinkTraits().MaxPacket(128).FullDuplex().ReportsState().Starts(VUB::Initiator::Either);
};


// One end of the connection: its adapter, its RX and TX characteristics, and the link over them.
template<typename LinkT>
struct EndOf {
	FakeBLEAdapter adapter;
	BLEAdapter::CharacteristicStatic<20> rx{ BLEAdapter::Uuid(0x4243), { .write = true, .writeWithoutResponse = true } };
	BLEAdapter::CharacteristicStatic<20> tx{ BLEAdapter::Uuid(0x4244), { .notify = true } };
	LinkT link{ adapter, rx, tx };


	EndOf() {
		adapter.SetStarted(true);
	}


	void Connect() {
		adapter.Raise(BLEAdapter::Event::Connected, bleConnection);
		tx.onSubscribe(bleConnection, true, false);
	}


	void Disconnect() {
		adapter.Raise(BLEAdapter::Event::Disconnected, bleConnection);
	}


	// Writes the bytes into RX, as the other end's notification arrives.
	void Write(std::span<const uint8> bytes) {
		adapter.RemoteWrite(rx, bytes, bleConnection);
	}
};


// Both ends of the connection.
template<typename LinkT>
struct PairOf {
	EndOf<LinkT> nearEnd;
	EndOf<LinkT> farEnd;


	void Connect() {
		nearEnd.Connect();
		farEnd.Connect();
	}


	void Fall() {
		nearEnd.Disconnect();
		farEnd.Disconnect();
	}
};


// Moves what one end notified into the other end's RX, and clears the notifications it moved.
template<typename EndType>
void Carry(EndType& from, EndType& to) {
	for (const FakeBLEAdapter::Notification& notification : from.adapter.notifications) {
		to.Write(std::span<const uint8>(notification.value.data(), notification.value.size()));
	}

	from.adapter.notifications.clear();
}


// One round: both stacks run, the near end's notifications reach the far end when carryNear is set (otherwise they are lost), and the far
// end's notifications reach the near end.
template<typename LinkT, typename NearStack, typename FarStack>
void Round(PairOf<LinkT>& pair, NearStack& near, FarStack& far, bool carryNear) {
	restartNowUs += 1000;
	near.Process();
	far.Process();
	if (carryNear) {
		Carry(pair.nearEnd, pair.farEnd);
	} else {
		pair.nearEnd.adapter.notifications.clear();
	}

	Carry(pair.farEnd, pair.nearEnd);
}


template<typename LinkT, typename NearStack, typename FarStack>
void RunRounds(PairOf<LinkT>& pair, NearStack& near, FarStack& far, uint32 rounds, bool carryNear) {
	for (uint32 round = 0; round < rounds; round++) {
		Round(pair, near, far, carryNear);
	}
}


// The responder's start tickets: each start it is given is held until the test finishes it. startsSeen counts the starts it was given.
using StartTicket = VUB::Ticket<Motor::MotorCommands, Motor::MotorCommand::start>;


inline std::array<StartTicket, 4> heldStarts{};
inline std::size_t startsSeen = 0;


void OnStartHeld(StartTicket ticket, const Motor::MotorStart& body) {
	(void)body;
	if (startsSeen < heldStarts.size()) {
		heldStarts[startsSeen] = ticket;
	}

	startsSeen++;
}


using ResponderHandlers = VUB::Handlers<
	VUB::On<Motor::MotorCommand::start, &OnStartHeld>>;


// What the requester recorded for each start it sent, by slot.
struct StartOutcome {
	std::size_t finals = 0;
	ResultStatus result = ResultStatus::notAvailable;
	Motor::MotorStatus status = Motor::MotorStatus::failed;
};


inline std::array<StartOutcome, 4> starts{};


template<std::size_t Slot>
void RecordStart(const VUB::Final<Motor::MotorStatus, Motor::MotorReport>& final) {
	starts[Slot].finals++;
	starts[Slot].result = final.result;
	starts[Slot].status = final.status;
}


void ReceiveNothing(const VUB::Meta&, std::span<const uint8>) {
}


// The requester and the responder of a link. The chains differ only in the link.
template<typename LinkT>
struct RequesterChain {
	using Type = VUB::Stack<+[]() {
		return VUB::Builder()
			.SendQueue(4)
			.Layer<VUB::Requests<Motor::MotorCommands, VUB::Handlers<>>>().Open(4)
			.Layer<VUB::ReliableOf<96, 4>>().Sessionless().Retries(3).TimeoutMs(200).Window(4).PayloadBytes(96)
			.Transform<VUB::Crc<Checksum::Crc16Modbus>>()
			.Framing<VUB::Cobs>()
			.template Link<LinkT>()
			.MaxPayload(96)
			.ReceiveRing(1024)
			.template OnReceive<&ReceiveNothing>()
			.template Clock<&RestartClockUs>();
	}>;
};


template<typename LinkT>
struct ResponderChain {
	using Type = VUB::Stack<+[]() {
		return VUB::Builder()
			.SendQueue(4)
			.Layer<VUB::Requests<Motor::MotorCommands, ResponderHandlers>>().Tickets(2)
			.Layer<VUB::ReliableOf<96, 4>>().Sessionless().Retries(3).TimeoutMs(200).Window(4).PayloadBytes(96)
			.Transform<VUB::Crc<Checksum::Crc16Modbus>>()
			.Framing<VUB::Cobs>()
			.template Link<LinkT>()
			.MaxPayload(96)
			.ReceiveRing(1024)
			.template OnReceive<&ReceiveNothing>()
			.template Clock<&RestartClockUs>();
	}>;
};


// Sends a start from the requester into slot Slot. The motor's start body is empty: the test checks only the request's path.
template<std::size_t Slot, typename StackType>
bool SendStart(StackType& requester) {
	starts[Slot] = StartOutcome{};
	auto handle = requester.Requests();
	return handle.template Send<Motor::MotorCommand::start, &RecordStart<Slot>>(Motor::MotorStart{}).IsOk();
}


void ResetRestartState() {
	restartNowUs = 0;
	startsSeen = 0;
	for (StartOutcome& outcome : starts) {
		outcome = StartOutcome{};
	}

	for (StartTicket& ticket : heldStarts) {
		ticket = StartTicket{};
	}
}


// A fall of the link with a held start and a return: the responder holds the start, the link falls and comes back, and a fresh requester
// sends a new start that the responder holds and finishes. The old start's ticket is closed by the restart, and the new start succeeds.
void TestFreshRequesterAfterFallSucceeds() {
	ResetRestartState();
	PairOf<PeerLink> pair;
	pair.Connect();
	RestartableOf<RequesterChain<PeerLink>::Type> near;
	near.emplace(pair.nearEnd.link);
	ResponderChain<PeerLink>::Type far(pair.farEnd.link);

	SIM_EXPECT(SendStart<0>(*near));
	RunRounds(pair, *near, far, 20, true);
	SIM_EXPECT(startsSeen == 1);

	pair.Fall();
	RunRounds(pair, *near, far, 5, true);
	pair.Connect();
	near.reset();
	near.emplace(pair.nearEnd.link);
	SIM_EXPECT(SendStart<1>(*near));
	RunRounds(pair, *near, far, 100, true);
	SIM_EXPECT(startsSeen == 2);

	Motor::MotorReport report{};
	report.speedRpm = 1200;
	SIM_EXPECT(heldStarts[1].Finish(Motor::MotorStatus::started, report) == ResultStatus::ok);
	RunRounds(pair, *near, far, 50, true);
	SIM_EXPECT(starts[1].finals == 1);
	SIM_EXPECT(starts[1].result == ResultStatus::ok);
	SIM_EXPECT(starts[1].status == Motor::MotorStatus::started);
	SIM_EXPECT(heldStarts[0].Open() == false);
	SIM_EXPECT(heldStarts[0].Finish(Motor::MotorStatus::started, report) == ResultStatus::notAvailable);
}


// A request the requester has open when the link falls is closed with reset when the link is back: its final is reset, and the responder
// closes the ticket it held for it.
void TestOpenRequestClosedWithResetAtFall() {
	ResetRestartState();
	PairOf<PeerLink> pair;
	pair.Connect();
	RestartableOf<RequesterChain<PeerLink>::Type> near;
	near.emplace(pair.nearEnd.link);
	ResponderChain<PeerLink>::Type far(pair.farEnd.link);

	SIM_EXPECT(SendStart<0>(*near));
	RunRounds(pair, *near, far, 20, true);
	SIM_EXPECT(startsSeen == 1);
	SIM_EXPECT(starts[0].finals == 0);

	pair.Fall();
	RunRounds(pair, *near, far, 5, true);
	pair.Connect();
	RunRounds(pair, *near, far, 100, true);
	SIM_EXPECT(starts[0].finals == 1);
	SIM_EXPECT(starts[0].result == ResultStatus::reset);
	SIM_EXPECT(heldStarts[0].Open() == false);
}


// The packets the requester's Reliable holds are not sent after the link returns: the start never reached the responder, the link falls with
// the packet still unacknowledged, and after the return the responder is given no start.
void TestHeldPacketsNotSentAfterReturn() {
	ResetRestartState();
	PairOf<PeerLink> pair;
	pair.Connect();
	RestartableOf<RequesterChain<PeerLink>::Type> near;
	near.emplace(pair.nearEnd.link);
	ResponderChain<PeerLink>::Type far(pair.farEnd.link);

	SIM_EXPECT(SendStart<0>(*near));
	RunRounds(pair, *near, far, 30, false);
	SIM_EXPECT(startsSeen == 0);

	pair.Fall();
	RunRounds(pair, *near, far, 5, false);
	pair.Connect();
	RunRounds(pair, *near, far, 300, true);
	SIM_EXPECT(startsSeen == 0);
}


// The control of the test above: a link without the trait keeps the session, so the packet the requester still holds is sent again when the
// link returns, and the responder is given the start.
void TestPlainLinkResendsHeldPacketAfterReturn() {
	ResetRestartState();
	PairOf<PlainLink> pair;
	pair.Connect();
	RestartableOf<RequesterChain<PlainLink>::Type> near;
	near.emplace(pair.nearEnd.link);
	ResponderChain<PlainLink>::Type far(pair.farEnd.link);

	SIM_EXPECT(SendStart<0>(*near));
	RunRounds(pair, *near, far, 30, false);
	SIM_EXPECT(startsSeen == 0);

	pair.Fall();
	RunRounds(pair, *near, far, 5, false);
	pair.Connect();
	RunRounds(pair, *near, far, 300, true);
	SIM_EXPECT(startsSeen == 1);
	SIM_EXPECT(starts[0].finals == 0);
}


int main() {
	TestFreshRequesterAfterFallSucceeds();
	TestOpenRequestClosedWithResetAtFall();
	TestHeldPacketsNotSentAfterReturn();
	TestPlainLinkResendsHeldPacketAfterReturn();
	return SimFinish("TestVubConnectionIsPeer");
}
