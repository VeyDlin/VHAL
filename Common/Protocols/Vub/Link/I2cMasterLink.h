#pragma once
#include <Protocols/Vub/Link/I2cLinkWire.h>
#include <Protocols/Vub/Link/I2cMasterBus.h>
#include <Protocols/Vub/LinkState.h>
#include <Protocols/Vub/LinkTraits.h>
#include <Protocols/Vub/Receiver.h>
#include <System/System.h>
#include <Utilities/Buffer/CopyBytes.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>
#include <type_traits>

namespace Vub {


// The VUB I2C master link: a packet link over the master port of an I2C adapter, to one slave address. It never blocks. Send and Poll only
// start asynchronous transfers through the bus (I2cMasterBus.h), and take their results in their next step, once the bus has handed the end
// over. The wire is the one of I2cLinkWire.h, which the slave link serves (I2cSlaveLink.h).
//
// The step, in this order. Send runs parts 1, 2 and 4; Poll runs all four.
//   1. The end. The stored end is taken in a critical section. On success the failure count resets and the link is up. A status stores
//      the length and receiveFree. A frame is held and the length becomes 0. A packet is gone and receiveFree is cleared. A drop makes the
//      length 0 and counts a too-long packet. A frame, a packet or a drop that succeeds also owes a status (statusOwed). On failure the
//      failure is counted. A failed packet write clears receiveFree and owes a status. A failed frame keeps its length, so it is retried.
//      A status read stamps the last status time at its end, either way.
//      A failed packet write keeps the packet queued, and it is sent again when the slave has room. When the failure came after the slave had
//      taken the whole packet, the slave gets a second copy. A stack without Reliable can see that duplicate, and Reliable discards it. The
//      link resends rather than lose the packet, since a lost packet is the worse outcome.
//      A transfer past transferTimeoutMs counts as failed too, and the link gives it up: bus.MarkStuck(this).
//   2. Down. The link goes down at failuresBeforeDown failures in a row, or while the bus is stuck. A stuck bus takes the link down at once:
//      counting the deadline toward failuresBeforeDown alone would leave the link up for ever behind a bus that never frees. Going down reports
//      the change, drops the outgoing packet and counts it, and clears the length and receiveFree. A held frame stays. A frame the slave served
//      and the link has not yet taken is lost when the link goes down: while down only a status runs, and that status lets the slave release
//      the frame (the let-go rule of I2cSlaveLink.h), so the frame is not read again. This is the accepted down case: Reliable above recovers
//      the packet.
//   3. Feed. In Poll only: a held frame goes to the receiver when it has room.
//   4. Start. When no transfer of this link runs, the first of these that applies starts: a drop (length above MaxPacket), a frame (length
//      above 0, no frame held), a packet (a packet waits and receiveFree is set), a status when due. While down, only a status, and only
//      when it is due by time. A start the bus refuses as busy is tried again at the next step and counts nothing. Any other refusal counts
//      as a failed transfer, and the down part of the next step acts on it.
//
// Status when due: before any status has ended, always. While up: statusOwed (set by Send, by a transfer that moved a packet, and by a failed
// packet write; cleared by a status that succeeds), or the ready line asserted while the last status showed no packet. In any state:
// idlePollMs since the last status ended, compared wrap-safe. The owed status learns receiveFree and a new packet promptly; the idle gap
// keeps the statuses from hammering the bus while nothing changes.
//
// The deadline. The asynchronous master of the ports has no timeout and the I2cAdapter API has no abort, so a slave that holds SCL low
// leaves a transfer running for good. The link gives a transfer up after transferTimeoutMs and marks the bus stuck (I2cMasterBus.h). The
// link does not reset the port: the application does, and then calls Recovered() on the bus. A late end of a given-up transfer is dropped
// by the bus and frees it.
//
// The deadline and an end on its way. When the deadline passes and the bus no longer holds the link's claim, the bus has released it in
// its end path and the completion is about to store the end. The link then waits, and starts nothing in Poll or Send, while it keeps the
// transfer running. The stored end finishes the transfer, with no timeout counted. Only if no end arrives within another
// transferTimeoutMs (the Recovered() precondition was broken) does the link count the transfer as failed. A stale end that comes after
// that count can reach the next transfer: the precondition excludes it. The wait belongs to its transfer: any finish of that transfer, by an
// end or by the count, clears it, so a later transfer never inherits it, and the wait only runs while a transfer is running.
//
// Lifetime. The destructor abandons the link's transfer at the bus. The bus then reads as stuck, and its end frees it when the
// end comes. The port still holds the link's buffers until then, so the buffers stay in the link until the end.
//
// Callbacks. The port's end comes in its interrupt, or from the ESP32 worker task. The completion stores the end only, and the step reads
// it in a critical section. The ready line of the pin constructor is an input the caller configures; the link only reads it.
//
// RAM: an outgoing buffer of MaxPacketBytes + 1 (byte 0 is the packet command), a frame buffer of MaxPacketBytes, a status buffer of 3 and
// a drop byte. The counters are plain fields the step owns.
struct I2cMasterLinkSettings {
	uint32 idlePollMs = 2;
	uint32 failuresBeforeDown = 3;
	uint32 transferTimeoutMs = 100;
};


template<typename Port, std::size_t MaxPacketBytes = 64, typename Pin = void>
class I2cMasterLink {
	static_assert(MaxPacketBytes > 0 && MaxPacketBytes <= 0xFFFF, "a packet of the I2C master link holds 1 to 65535 bytes, since its length is 2 bytes");

public:
	static constexpr LinkTraits traits = LinkTraits().Framed().MaxPacket(MaxPacketBytes).HalfDuplex().ReportsState().Starts(Initiator::Self);


private:
	using Error = typename Port::Error;
	using Bus = I2cMasterBus<Port>;


	enum class TransferKind : uint8 {
		None,
		Status,
		Frame,
		Packet,
		Drop
	};


	static constexpr uint8 statusCommandByte = static_cast<uint8>(I2cLinkCommand::Status);
	static constexpr uint8 frameCommandByte = static_cast<uint8>(I2cLinkCommand::Frame);
	static constexpr uint8 packetCommandByte = static_cast<uint8>(I2cLinkCommand::Packet);
	static constexpr uint8 dropCommandByte = static_cast<uint8>(I2cLinkCommand::Drop);

	Bus* bus;
	uint8 deviceAddress;
	I2cMasterLinkSettings settings;
	Pin* readyLine = nullptr;
	StateSink sink;
	bool up = false;

	// The transfer this link runs, and when it started. Only the step changes them.
	TransferKind runningKind = TransferKind::None;
	uint32 transferStart = 0;

	// Shared with the completion: the end the port reported. The step takes it in a critical section.
	volatile bool endStored = false;
	volatile Error endError = Error::None;

	// Set when a deadline found the claim gone and no end stored yet: the link waits for the end, and starts nothing (see TakeEnd).
	bool endAwaited = false;
	uint32 endAwaitStart = 0;

	// What the last status showed, and when the last status ended.
	bool statusHasEnded = false;
	uint32 lastStatusTime = 0;
	uint16 statusLength = 0;
	bool statusReceiveFree = false;
	bool statusShowedNoPacket = false;
	bool statusOwed = false;

	// The outgoing packet. Byte 0 is the packet command, so the packet goes out as one write.
	std::array<uint8, MaxPacketBytes + 1> outgoing{};
	std::size_t outgoingLength = 0;
	bool outgoingWaiting = false;

	// The received frame, held until the receiver has room.
	std::array<uint8, MaxPacketBytes> frameBuffer{};
	uint16 heldFrameLength = 0;
	bool frameHeld = false;

	std::array<uint8, i2cLinkStatusBytes> statusBuffer{};
	std::array<uint8, 1> dropBuffer{};

	uint32 failuresInARow = 0;
	uint32 droppedOnDown = 0;
	uint32 droppedTooLong = 0;
	uint32 failedTransfers = 0;
	uint32 transfersPastDeadline = 0;


public:
	I2cMasterLink(Bus& masterBus, uint8 address, I2cMasterLinkSettings linkSettings = {}) requires std::is_void_v<Pin> : bus(&masterBus), deviceAddress(address), settings(linkSettings) {
	}


	// A link with a ready line reads the line. The caller configures it as an input.
	template<typename LinePin = Pin> requires (!std::is_void_v<LinePin>)
	I2cMasterLink(Bus& masterBus, uint8 address, I2cMasterLinkSettings linkSettings, LinePin& line) : bus(&masterBus), deviceAddress(address), settings(linkSettings), readyLine(&line) {
	}


	// The port's callbacks capture the bus, and the bus calls this link through its owner pointer. The link abandons its transfer at the bus
	// when it goes, so the bus never calls a link that no longer exists.
	~I2cMasterLink() {
		bus->Abandon(this);
	}


	// The port's callbacks capture the bus, which holds this link as its owner pointer, so the link stays where it is.
	I2cMasterLink(const I2cMasterLink&) = delete;


	I2cMasterLink& operator=(const I2cMasterLink&) = delete;


	// The stack gives its state sink here. The link reports its state at once, down at first, and on each change.
	void SetStateSink(StateSink value) {
		sink = value;
		sink.Report(up);
	}


	// Runs the step and feeds the receiver: the end, the down check, a held frame to the receiver, then the next start.
	void Poll(Receiver receiver) {
		uint32 now = Now();
		TakeEnd(now);
		CheckDown();
		FeedHeldFrame(receiver);
		StartNextTransfer(now);
	}


	// True when the link is up and no outgoing packet waits, so the next Send is taken.
	bool Ready() const {
		return up && !outgoingWaiting;
	}


	// Takes a packet for the slave. A packet of 0 bytes or more than MaxPacket is invalidParameter; a link that is down, or that has an
	// outgoing packet waiting, is busy. Otherwise the packet is copied behind its command byte, the step runs, and the result is ok.
	ResultStatus Send(std::span<const uint8> packet) {
		if (packet.empty() || packet.size() > MaxPacketBytes) {
			return ResultStatus::invalidParameter;
		}

		if (!up || outgoingWaiting) {
			return ResultStatus::busy;
		}

		outgoing[0] = packetCommandByte;
		CopyBytes(outgoing.data() + 1, packet.data(), packet.size());
		outgoingLength = packet.size();
		outgoingWaiting = true;
		statusOwed = true;

		uint32 now = Now();
		TakeEnd(now);
		CheckDown();
		StartNextTransfer(now);
		return ResultStatus::ok;
	}


	bool Up() const {
		return up;
	}


	// The outgoing packets dropped because the link went down.
	uint32 DroppedOnDown() const {
		return droppedOnDown;
	}


	// The received packets longer than MaxPacket, which a drop let go of.
	uint32 DroppedTooLong() const {
		return droppedTooLong;
	}


	// The transfers that failed: an error, a refused start, or a transfer given up at its deadline.
	uint32 FailedTransfers() const {
		return failedTransfers;
	}


	// The transfers given up at transferTimeoutMs.
	uint32 TransfersPastDeadline() const {
		return transfersPastDeadline;
	}


private:
	static uint32 Now() {
		return static_cast<uint32>(System::GetMs());
	}


	// Runs in the port's interrupt, or on the ESP32 from its worker task. It stores the end only, in a critical section, so the step
	// never reads an error that is not yet with its flag.
	static void OnTransferEnd(void* owner, Error error) {
		I2cMasterLink* link = static_cast<I2cMasterLink*>(owner);
		System::CriticalSection(true);
		link->endError = error;
		link->endStored = true;
		System::CriticalSection(false);
	}


	// Takes the stored end and its error in a critical section. Returns false when no end is stored.
	bool TakeStoredEnd(Error& error) {
		bool ended = false;
		System::CriticalSection(true);
		if (endStored) {
			ended = true;
			error = endError;
			endStored = false;
		}

		System::CriticalSection(false);
		return ended;
	}


	// A stored end finishes the running transfer. An end with no transfer running is cleared and ignored.
	void FinishStoredEnd(Error error, uint32 now) {
		if (runningKind == TransferKind::None) {
			return;
		}

		FinishTransfer(error, now);
	}


	// The end check of the step. A stored end is taken first, so an end that came before the deadline is never a timeout.
	// While endAwaited is set (the bus released the claim at the deadline and its end is on its way), the transfer is still running, so
	// Poll and Send start nothing: StartNextTransfer returns while runningKind is set. The stored end finishes the transfer. If no end
	// arrives within another transferTimeoutMs, the Recovered() precondition was broken: the transfer is counted as failed, not as a
	// timeout, and endAwaited is cleared.
	// Past the deadline, the transfer is given up only when the bus still holds the claim (MarkStuck). When it does not, the end is on
	// its way: the completion stores it a moment after the bus clears the claim, so a stored end is taken now, and otherwise the wait starts.
	void TakeEnd(uint32 now) {
		Error error = Error::None;
		if (TakeStoredEnd(error)) {
			FinishStoredEnd(error, now);
			return;
		}

		if (endAwaited) {
			if (runningKind == TransferKind::None) {
				endAwaited = false;
				return;
			}

			if (static_cast<uint32>(now - endAwaitStart) < settings.transferTimeoutMs) {
				return;
			}

			endAwaited = false;
			TransferKind kind = runningKind;
			runningKind = TransferKind::None;
			EndFailed(kind, now);
			return;
		}

		if (runningKind == TransferKind::None || static_cast<uint32>(now - transferStart) < settings.transferTimeoutMs) {
			return;
		}

		if (bus->MarkStuck(this)) {
			TimeOutTransfer(now);
			return;
		}

		if (TakeStoredEnd(error)) {
			FinishStoredEnd(error, now);
			return;
		}

		endAwaited = true;
		endAwaitStart = now;
	}


	// Every finish of a transfer comes here, with its end or its failure. The wait for an end (endAwaited) ends with the transfer it waited for.
	void FinishTransfer(Error error, uint32 now) {
		TransferKind kind = runningKind;
		runningKind = TransferKind::None;
		endAwaited = false;
		if (error != Error::None) {
			EndFailed(kind, now);
			return;
		}

		failuresInARow = 0;
		SetUp(true);
		if (kind == TransferKind::Status) {
			StampStatus(now);
			StoreStatus();
		} else if (kind == TransferKind::Frame) {
			HoldFrame();
		} else if (kind == TransferKind::Packet) {
			outgoingWaiting = false;
			statusReceiveFree = false;
			statusOwed = true;
		} else if (kind == TransferKind::Drop) {
			statusLength = 0;
			droppedTooLong++;
			statusOwed = true;
		}
	}


	// A failed transfer: counted. A status read still stamps the time. A failed packet write clears receiveFree and owes a status. The packet
	// stays queued (outgoingWaiting is not cleared), so it is sent again when the slave has room; see the step above.
	void EndFailed(TransferKind kind, uint32 now) {
		CountFailure();
		if (kind == TransferKind::Status) {
			StampStatus(now);
		} else if (kind == TransferKind::Packet) {
			statusReceiveFree = false;
			statusOwed = true;
		}
	}


	// The deadline, after MarkStuck returned true: the transfer is counted as failed and given up. The bus is stuck, and the late end frees it.
	void TimeOutTransfer(uint32 now) {
		TransferKind kind = runningKind;
		runningKind = TransferKind::None;
		transfersPastDeadline++;
		EndFailed(kind, now);
	}


	void StampStatus(uint32 now) {
		statusHasEnded = true;
		lastStatusTime = now;
	}


	// The status: the length is 2 bytes, little-endian, then the flags (bit 0 is receiveFree).
	void StoreStatus() {
		statusLength = static_cast<uint16>((static_cast<uint16>(statusBuffer[1]) << 8U) | statusBuffer[0]);
		statusReceiveFree = (statusBuffer[2] & i2cLinkReceiveFree) != 0;
		statusShowedNoPacket = statusLength == 0;
		statusOwed = false;
	}


	// A frame that is read is held for the receiver. Its length is 0 until the next status shows the slave's pending packet again.
	void HoldFrame() {
		frameHeld = true;
		heldFrameLength = statusLength;
		statusLength = 0;
		statusOwed = true;
	}


	void CountFailure() {
		failedTransfers++;
		if (failuresInARow < settings.failuresBeforeDown) {
			failuresInARow++;
		}
	}


	// Going down: reported, the outgoing packet dropped and counted, and the length and receiveFree cleared. A held frame stays.
	void CheckDown() {
		if (!up) {
			return;
		}

		if (failuresInARow < settings.failuresBeforeDown && !bus->IsStuck()) {
			return;
		}

		SetUp(false);
		if (outgoingWaiting) {
			outgoingWaiting = false;
			droppedOnDown++;
		}

		statusLength = 0;
		statusReceiveFree = false;
	}


	void SetUp(bool value) {
		if (up != value) {
			up = value;
			sink.Report(value);
		}
	}


	void FeedHeldFrame(Receiver receiver) {
		if (frameHeld && receiver.Room() > 0) {
			receiver.FeedPacket(std::span<const uint8>(frameBuffer.data(), heldFrameLength));
			frameHeld = false;
		}
	}


	// Starts at most one transfer. A start the bus refuses as busy is tried again at the next step, and counts nothing.
	void StartNextTransfer(uint32 now) {
		if (runningKind != TransferKind::None) {
			return;
		}

		TransferKind kind = ChooseTransfer(now);
		if (kind == TransferKind::None) {
			return;
		}

		ResultStatus status = StartTransfer(kind);
		if (status == ResultStatus::ok) {
			runningKind = kind;
			transferStart = now;
			endAwaited = false;
			return;
		}

		if (status != ResultStatus::busy) {
			CountFailure();
		}
	}


	// The first transfer that applies, in the order of the step. While down, only a status, and only when it is due by time.
	TransferKind ChooseTransfer(uint32 now) {
		if (up) {
			if (static_cast<std::size_t>(statusLength) > MaxPacketBytes) {
				return TransferKind::Drop;
			}

			if (statusLength > 0 && !frameHeld) {
				return TransferKind::Frame;
			}

			if (outgoingWaiting && statusReceiveFree) {
				return TransferKind::Packet;
			}
		}

		if (StatusIsDue(now)) {
			return TransferKind::Status;
		}

		return TransferKind::None;
	}


	// Before any status has ended, a status is due. Otherwise the idle gap decides, and while up, a status owed or the ready line over an
	// empty status is due as well.
	bool StatusIsDue(uint32 now) {
		if (!statusHasEnded) {
			return true;
		}

		if (static_cast<uint32>(now - lastStatusTime) >= settings.idlePollMs) {
			return true;
		}

		if (!up) {
			return false;
		}

		return statusOwed || (statusShowedNoPacket && ReadyLineAsserted());
	}


	bool ReadyLineAsserted() {
		if constexpr (std::is_void_v<Pin>) {
			return false;
		} else {
			return readyLine->GetState();
		}
	}


	ResultStatus StartTransfer(TransferKind kind) {
		if (kind == TransferKind::Status) {
			return StartStatusRead();
		}

		if (kind == TransferKind::Frame) {
			return StartFrameRead();
		}

		if (kind == TransferKind::Packet) {
			return StartPacketWrite();
		}

		return StartDropWrite();
	}


	ResultStatus StartStatusRead() {
		return bus->StartRead(this, &I2cMasterLink::OnTransferEnd, deviceAddress, statusCommandByte, statusBuffer.data(), static_cast<uint32>(i2cLinkStatusBytes));
	}


	ResultStatus StartFrameRead() {
		return bus->StartRead(this, &I2cMasterLink::OnTransferEnd, deviceAddress, frameCommandByte, frameBuffer.data(), static_cast<uint32>(statusLength));
	}


	ResultStatus StartPacketWrite() {
		return bus->StartWrite(this, &I2cMasterLink::OnTransferEnd, deviceAddress, outgoing.data(), static_cast<uint32>(outgoingLength + 1));
	}


	ResultStatus StartDropWrite() {
		dropBuffer[0] = dropCommandByte;
		return bus->StartWrite(this, &I2cMasterLink::OnTransferEnd, deviceAddress, dropBuffer.data(), 1U);
	}
};

}
