#pragma once
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <span>


// The pure rules of the nRF52 TWIS slave: the order of the callbacks of a transfer, the hold, and the errors. It has no register in it.
// The adapter (I2cSlaveAdapterNRF52.h) reads the TWIS events and calls one of the On... methods with the count from RXD.AMOUNT; the
// method returns the task the adapter must trigger, and calls the callbacks through the Sink it is given.
//
// The Sink has six methods: AddressMatch(bool isRead), Read(uint8 data), Write() returning the uint8 to send, Stop(bool wasRead),
// EndTransfer() and OverUnderRun(). The adapter's sink calls the user callbacks (CallSlaveAddressMatch and the others of I2cAdapter).
//
// The TWIS stretches SCL after a READ or a WRITE event until the slave triggers PREPARETX or PREPARERX (nRF52840 PS, the TWIS chapter,
// section "TWI slave responding to a read command" and the write section: "If the internal 'TX prepared' flag is not set when the read
// command is received, the TWI slave will stretch the master's clock until the PREPARETX task is triggered"). So the hold is to return
// no prepare task until ReleaseSlave, and the release replays the match, which calls AddressMatch a second time and then prepares.
//
// The callback order follows I2cAdapter.h. A write is AddressMatch(false), Read per received byte, Stop(false), EndTransfer. A read is
// AddressMatch(true), Write per byte of the transmit buffer, Stop(true), EndTransfer. The received bytes are delivered at the end of the
// transfer, because the EasyDMA stores them in the buffer while the master clocks them. A READ event while a write is open is a repeated
// START: the write's bytes are delivered and the next AddressMatch follows, with no Stop between.
//
// Rules (as the STM32 reviews settled them): the hold is decided after the callback returns; the hold flags are volatile and the adapter
// reads and clears them in one critical section; a stop ends the listen and the hold and calls no callback; an error ends a hold without
// a replay; a stop inside the callback arms nothing; a stop or a release without a hold does nothing.
class TwisSlaveSequence {
public:
	// What the adapter triggers after a call. none: nothing (the transfer goes on with its own events, or a hold or a stop is in effect).
	// prepareReceive: set RXD to the receive buffer and trigger PREPARERX (TASKS_PREPARERX). prepareTransmit: set TXD to the transmit
	// buffer and trigger PREPARETX (TASKS_PREPARETX). stop: trigger TASKS_STOP, which ends the transfer with a STOPPED event.
	enum class Action : uint8 {
		none,
		prepareReceive,
		prepareTransmit,
		stop
	};


private:
	// The buffers of the transfers. The adapter gives them to the TWIS registers, and the sequence reads and fills them.
	std::span<uint8> receiveBuffer;
	std::span<uint8> transmitBuffer;

	// True while the listen is on. The interrupt reads it and a stop from a thread clears it, so it is volatile. A stop clears it, and then
	// no call arms anything.
	volatile bool listening = false;

	// True only while the AddressMatch callback runs: the one place where RequestHold is valid. Set and cleared by ServeMatch, which runs
	// in the interrupt and in the replay of ReleaseSlave, so it is volatile.
	volatile bool inAddressMatch = false;

	// The hold state. The interrupt sets and clears it, and ReleaseSlave reads and clears it from a thread, so all three are volatile:
	// holdPending is the request of the callback; replayPending is true from a held match until its replay is taken, and heldIsRead is
	// the direction of that match. ReleaseSlave takes all of them in one critical section (TakeHold), and the replay runs after it.
	volatile bool holdPending = false;
	volatile bool replayPending = false;
	volatile bool heldIsRead = false;

	// True from BeginReplay to EndReplay, and the task that runs the replay. A stop from another task reads them and waits (ReplayOfAnotherTask).
	volatile bool replaying = false;
	const void *volatile replayOwner = nullptr;

	// The transfer that is open: a write waits for its STOPPED (or a READ, which is a repeated START), and a read waits for its STOPPED.
	// The interrupt sets and clears them, and a stop from a thread clears them, so they are volatile.
	volatile bool writeOpen = false;
	volatile bool readOpen = false;


public:
	// Sets the buffers of the transfers. EasyDMA reads and writes them during a transfer, so they cannot change while the listen is on:
	// the call returns busy then, and the buffers stay as they were.
	ResultStatus SetBuffers(std::span<uint8> receive, std::span<uint8> transmit) {
		if (listening) {
			return ResultStatus::busy;
		}

		receiveBuffer = receive;
		transmitBuffer = transmit;
		return ResultStatus::ok;
	}


	// Turns the listen on. Both buffers must be set: the TWIS needs them for PREPARERX and PREPARETX.
	ResultStatus StartListen() {
		if (receiveBuffer.empty() || transmitBuffer.empty()) {
			return ResultStatus::invalidParameter;
		}

		listening = true;
		holdPending = false;
		replayPending = false;
		writeOpen = false;
		readOpen = false;
		return ResultStatus::ok;
	}


	// Turns the listen off. It calls no callback. The adapter disables the TWIS, which ends the transfer. From this call on, Admitted returns
	// none for any action, so the adapter, which checks it in the same critical section as the stop, triggers no PREPARE.
	void StopListen() {
		listening = false;
		holdPending = false;
		replayPending = false;
		writeOpen = false;
		readOpen = false;
	}


	bool Listening() const {
		return listening;
	}


	// True while the listen is on, or a hold or a replay is pending. The adapter refuses SetParameters and the buffers with busy then
	// (ruling 36): a change of the parameters would stop a listen that the caller has not stopped.
	bool Busy() const {
		return listening || holdPending || replayPending;
	}


	// The action the adapter may trigger. A replay returns its prepare before the adapter arms it, and the adapter arms it only if the
	// listen is still on. The adapter calls this inside the critical section of the arm, the one StopSlaveListen also takes.
	Action Admitted(Action action) const {
		return listening ? action : Action::none;
	}


	// A replay runs in the task that calls ReleaseSlave, the owner. BeginReplay records the owner when the replay is taken, and EndReplay clears
	// it when the replay has finished. ReplayOfAnotherTask is true while a replay of another task runs: a stop from another task waits for it,
	// and a stop from the owner (inside the replayed callback) does not wait, since the replay ends when that callback returns.
	void BeginReplay(const void *caller) {
		replaying = true;
		replayOwner = caller;
	}


	void EndReplay() {
		replaying = false;
		replayOwner = nullptr;
	}


	bool ReplayOfAnotherTask(const void *caller) const {
		return replaying && replayOwner != caller;
	}


	std::span<uint8> ReceiveBuffer() const {
		return receiveBuffer;
	}


	std::span<uint8> TransmitBuffer() const {
		return transmitBuffer;
	}


	// Asks for a hold. Valid only inside the AddressMatch callback: outside it the result is busy, and after a stop it is notSupported.
	ResultStatus RequestHold() {
		if (!inAddressMatch) {
			return ResultStatus::busy;
		}

		if (!listening) {
			return ResultStatus::notSupported;
		}

		holdPending = true;
		return ResultStatus::ok;
	}


	// Takes the whole hold: reads and clears the request and the pending replay, and returns the direction of the held match in wasRead.
	// True means the release replays that match. The adapter calls it inside one critical section, so the read and the clear are one step.
	bool TakeHold(bool& wasRead) {
		const bool replay = replayPending && listening;
		wasRead = heldIsRead;
		holdPending = false;
		replayPending = false;
		return replay;
	}


	// The event of a WRITE: the master addresses the slave to write. A write that was open ends first, as a repeated START does.
	template<typename Sink>
	Action OnWriteEvent(uint32 receivedCount, Sink& sink) {
		return StartMatch(false, receivedCount, sink);
	}


	// The event of a READ: the master addresses the slave to read. After an open write it is a repeated START.
	template<typename Sink>
	Action OnReadEvent(uint32 receivedCount, Sink& sink) {
		return StartMatch(true, receivedCount, sink);
	}


	// The event of a STOPPED: the transfer ended. The received bytes are delivered first, then Stop and EndTransfer. A stop also ends
	// any hold, since no transfer is left to hold.
	template<typename Sink>
	Action OnStoppedEvent(uint32 receivedCount, Sink& sink) {
		holdPending = false;
		replayPending = false;
		if (writeOpen) {
			DeliverReceived(receivedCount, sink);
		}

		// A stop inside a Read of the delivery ends the transfer with no Stop or EndTransfer (ruling 34).
		if (listening && (writeOpen || readOpen)) {
			sink.Stop(readOpen);
			sink.EndTransfer();
		}

		writeOpen = false;
		readOpen = false;
		return Action::none;
	}


	// The event of an error. An overflow (a received byte past the buffer) is reported as OverUnderRun and ends the transfer, so its
	// STOPPED gives no bytes, Stop or EndTransfer (ruling 35); after a stop it calls nothing (ruling 34). The overread of a long read is
	// the normal end and is passed as overflowed false. Any error ends a hold, and then the adapter stops the transfer: the held match is
	// dropped, not replayed.
	template<typename Sink>
	Action OnErrorEvent(bool overflowed, Sink& sink) {
		const bool endedHold = holdPending || replayPending;
		holdPending = false;
		replayPending = false;
		if (overflowed) {
			const bool transferOpen = writeOpen || readOpen;
			writeOpen = false;
			readOpen = false;
			if (listening && transferOpen) {
				sink.OverUnderRun();
			}
		}

		if (endedHold) {
			return Action::stop;
		}

		return Action::none;
	}


	// The replay of a held match, called by ReleaseSlave after TakeHold returned true, with the direction TakeHold gave. It runs the
	// callback and the prepare outside the critical section, so it may take a long time.
	template<typename Sink>
	Action Replay(bool wasRead, Sink& sink) {
		if (!listening) {
			return Action::none;
		}

		return ServeMatch(wasRead, sink);
	}


private:
	// A new address match. An open write ends without a Stop (a repeated START), so its bytes are delivered first.
	template<typename Sink>
	Action StartMatch(bool isRead, uint32 receivedCount, Sink& sink) {
		if (!listening) {
			return Action::none;
		}

		if (writeOpen) {
			DeliverReceived(receivedCount, sink);
		}

		// A stop inside a Read of the delivery ends here: the new match is not reported (ruling 34).
		if (!listening) {
			return Action::none;
		}

		writeOpen = false;
		readOpen = false;
		return ServeMatch(isRead, sink);
	}


	// Calls AddressMatch, then decides from the hold and the stop. On a hold nothing is prepared, and the match is kept for the replay.
	// Otherwise a read fills the transmit buffer (one Write per byte) and asks for PREPARETX, and a write asks for PREPARERX.
	template<typename Sink>
	Action ServeMatch(bool isRead, Sink& sink) {
		inAddressMatch = true;
		sink.AddressMatch(isRead);
		inAddressMatch = false;

		if (!listening) {
			return Action::none;
		}

		writeOpen = !isRead;
		readOpen = isRead;

		if (holdPending) {
			replayPending = true;
			heldIsRead = isRead;
			return Action::none;
		}

		if (isRead) {
			// A stop inside a Write ends the fill there, and nothing is prepared (ruling 34).
			for (uint8& byte : transmitBuffer) {
				byte = sink.Write();
				if (!listening) {
					return Action::none;
				}
			}

			return Action::prepareTransmit;
		}

		return Action::prepareReceive;
	}


	// Delivers the received bytes, one Read each. The count is capped at the buffer: a byte past it was NACKed by the TWIS (the OVERFLOW
	// error), so it is not in the buffer and is not delivered.
	template<typename Sink>
	void DeliverReceived(uint32 receivedCount, Sink& sink) {
		const std::size_t count = receivedCount < receiveBuffer.size() ? static_cast<std::size_t>(receivedCount) : receiveBuffer.size();
		for (std::size_t index = 0; index < count && listening; index++) {
			sink.Read(receiveBuffer[index]);
		}
	}
};
