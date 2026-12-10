#pragma once
#include "AciProtocol.h"
#include <Utilities/Callback/Function.h>
#include <VHAL.h>


// Citations of the old nRF8001 driver (`nRF8001.h`, `BLE*.h`, `utility/...`) refer to it as it was at commit d693b65, before it was removed.
//
// The SPI transport of the nRF8001: the REQN, RDYN and RESET lines and the frame exchange. The application configures the SPI
// (see the README of the folder): mode 0, least significant bit first, the clock the old transport used. The frame of the chip
// is one exchange in two parts, as the old driver does it (hal_aci_tl.cpp:176 to :209):
//
//   1. REQN goes low. Two bytes go out: the length of the command, then its first byte. The chip answers with its status
//      byte and the length of the event it has for us.
//   2. The rest goes out in one transfer, as long as the longer of the two lengths, so the chip gets every byte of the
//      command and we get every byte of the event. Bytes past the command are zeros.
//   3. REQN goes high.
//
// The chip raises RDYN when it has an event or is ready for a command. Poll() follows the old event check
// (hal_aci_tl.cpp:97 to :143): with RDYN high it only asserts REQN when a command waits; with RDYN low it exchanges one frame.
// There is no receive queue here: Poll() returns the event to the caller at once.
//
// The lines are configured by Configure(), and Reset() pulses RESET as the old driver does (hal_aci_tl.cpp:221 to :227).
class AciTransport {
public:
	// Commands that wait for the chip at once. A full queue refuses the next command.
	static constexpr uint8 queueDepth = 8;

	// RESET is held low for this long, hal_aci_tl.cpp:224.
	static constexpr uint32 resetLowMs = 100U;

	// The lines settle this long after the reset, hal_aci_tl.cpp:345.
	static constexpr uint32 settleMs = 30U;


private:
	// Bytes of one exchange: the two-byte first part and the longest second part, plus one.
	static constexpr uint8 exchangeSize = AciProtocol::maxLength + 3;

	ASPI &spi;
	AGPIO &reqn;
	AGPIO &rdyn;
	AGPIO &reset;

	AciFrame queue[queueDepth] = {};
	uint8 queueHead = 0;
	uint8 queueCount = 0;


public:
	AciTransport(ASPI &spiBus, AGPIO &requestPin, AGPIO &readyPin, AGPIO &resetPin)
		: spi(spiBus),
		reqn(requestPin),
		rdyn(readyPin),
		reset(resetPin) { }


	// REQN and RESET are outputs, held high and idle. RDYN is an input with a pull-up (hal_aci_tl.cpp:327, :330, :333). With
	// readyInterrupt, RDYN is an interrupt on its falling edge instead, and onReady is set as its callback before the edge is
	// enabled, so no edge is missed. Poll() reads the level as before.
	ResultStatus Configure(bool readyInterrupt, Callback::Function<void(bool state)> onReady) {
		ResultStatus status = reset.SetParameters({ AGPIO::Mode::Output });
		if (status != ResultStatus::ok) {
			return status;
		}

		reset.Set();
		status = reqn.SetParameters({ AGPIO::Mode::Output });
		if (status != ResultStatus::ok) {
			return status;
		}

		reqn.Set();
		if (readyInterrupt) {
			rdyn.SetOnInterrupt(onReady);
			return rdyn.SetParameters({ AGPIO::Mode::InterruptFalling, AGPIO::Pull::Up });
		}

		return rdyn.SetParameters({ AGPIO::Mode::Input, AGPIO::Pull::Up });
	}


	// Pulses RESET low for resetLowMs, then waits for the lines to settle. The command queue is emptied: nothing sent before
	// the reset reaches the chip that comes up.
	ResultStatus Reset() {
		reset.Reset();
		System::DelayMs(resetLowMs);
		reset.Set();
		reqn.Set();
		System::DelayMs(settleMs);
		ClearQueue();
		return ResultStatus::ok;
	}


	// Queues a command. busy when the queue is full, invalidParameter when the command is longer than the transfer carries.
	// A queued command lowers REQN at once, so the chip answers with its RDYN edge without a Process() call first: the old
	// transport did the same after a successful enqueue (hal_aci_tl.cpp:359 to :383 at d693b65). There is no receive queue
	// here, so the old check on that queue has no counterpart.
	ResultStatus Enqueue(const AciFrame &command) {
		if (command.bytes[0] > AciProtocol::maxLength) {
			return ResultStatus::invalidParameter;
		}

		if (queueCount == queueDepth) {
			return ResultStatus::busy;
		}

		uint8 slot = static_cast<uint8>((queueHead + queueCount) % queueDepth);
		queue[slot] = command;
		queueCount++;
		reqn.Reset();
		return ResultStatus::ok;
	}


	// One step of the event check. Returns true when an event was received, and then event holds its frame.
	bool Poll(AciFrame &event) {
		if (rdyn.GetState()) {
			if (queueCount > 0) {
				reqn.Reset();
			}

			return false;
		}

		AciFrame command;
		if (queueCount > 0) {
			command = queue[queueHead];
			queueHead = static_cast<uint8>((queueHead + 1) % queueDepth);
			queueCount--;
		}

		bool received = Exchange(command, event);

		// More commands wait: request the next exchange, as the old driver does after each transfer.
		if (queueCount > 0) {
			reqn.Reset();
		}

		return received;
	}


	// True while RDYN is low: the chip has an event or is ready for a command. With no edge left to wait for, the caller
	// asks this to see whether Process() has more to move.
	bool IsReadyAsserted() {
		return !rdyn.GetState();
	}


	uint8 GetQueuedCount() const {
		return queueCount;
	}


	void ClearQueue() {
		queueHead = 0;
		queueCount = 0;
	}


private:
	// Sends the command and receives the event (hal_aci_tl.cpp:170 to :209). Returns true when the chip had an event.
	bool Exchange(const AciFrame &command, AciFrame &event) {
		uint8 commandLength = command.bytes[0];

		// The transmit buffer is the command frame, so byte k of the exchange is byte k of the frame.
		uint8 txBytes[exchangeSize] = {};
		uint8 rxBytes[exchangeSize] = {};
		for (uint8 index = 0; index <= commandLength; index++) {
			txBytes[index] = command.bytes[index];
		}

		// One window for both parts, so chip select stays asserted between them when the port drives it.
		reqn.Reset();
		spi.Continuous(true);
		spi.WriteReadArray<uint8>(&txBytes[0], &rxBytes[0], 2);

		uint8 eventLength = rxBytes[1];
		if (eventLength > AciProtocol::maxLength) {
			eventLength = AciProtocol::maxLength;
		}

		// The event is the length byte followed by eventLength bytes, which sit one byte later in the exchange.
		uint8 remaining = eventLength;
		if (commandLength > 0 && commandLength - 1 > remaining) {
			remaining = static_cast<uint8>(commandLength - 1);
		}

		if (remaining > AciProtocol::maxLength) {
			remaining = AciProtocol::maxLength;
		}

		if (remaining > 0) {
			spi.WriteReadArray<uint8>(&txBytes[2], &rxBytes[2], remaining);
		}

		spi.Continuous(false);
		reqn.Set();

		event = AciFrame{};
		event.bytes[0] = eventLength;
		for (uint8 index = 1; index <= eventLength; index++) {
			event.bytes[index] = rxBytes[index + 1];
		}

		return eventLength > 0;
	}
};
