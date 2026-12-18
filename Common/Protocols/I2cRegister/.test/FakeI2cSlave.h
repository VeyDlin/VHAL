#pragma once
#include <Utilities/Callback/Function.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <span>
#include <vector>


// A host stand-in for an I2C adapter in slave mode, with the setters of the slave contract. The master side drives a transfer through the
// callbacks in the order of the contract: a write is an address match with false, then the bytes, then a stop with false; a read is an
// address match with true, then the bytes the slave gives, then a stop with true; a repeated START is the next address match with no stop
// before it; a probe is an address match with false and a stop with false.
//
// An address match that the slave holds stops the transfer where it is. ReleaseSlave replays the match, as the port does, and the
// transfer goes on from there. The callbacks run in the calling thread, so a test is the interrupt and the thread at once.
class FakeI2cSlave {
public:
	// The errors of the adapter's contract, in the order of I2cAdapter::Error.
	enum class Error { None, SlaveAddressMatch, Busy, ArbitrationLost, OverUnderRun, AcknowledgeFailure, MisplacedStartStop };


private:
	// One part of a transfer: the address match of a read or a write, and its data. A write sends writeBytes; a read takes readCount bytes.
	// An aborted segment ends with the adapter's error, not with a stop.
	struct Segment {
		bool isRead = false;
		std::vector<uint8> writeBytes;
		std::size_t readCount = 0;
		bool abortedByError = false;
	};


	Callback::Function<void(bool isRead)> onAddressMatch;
	Callback::Function<void(uint8 data)> onRead;
	Callback::Function<uint8()> onWrite;
	Callback::Function<void(bool wasRead)> onStop;
	Callback::Function<void(Error errorType)> onError;
	bool supportsHold = true;
	bool holdRefused = false;
	bool listening = false;
	bool inAddressMatch = false;
	bool holdRequested = false;
	bool suspended = false;
	bool addressDelivered = false;
	uint32 holdCount = 0;
	std::vector<Segment> transfer;
	std::size_t segmentIndex = 0;
	std::size_t position = 0;
	std::vector<uint8> received;


public:
	explicit FakeI2cSlave(bool canHold) : supportsHold(canHold) {
	}


	FakeI2cSlave() : FakeI2cSlave(true) {
	}


	void SetOnSlaveAddressMatch(Callback::Function<void(bool isRead)> handler) {
		onAddressMatch = handler;
	}


	void SetOnSlaveRead(Callback::Function<void(uint8 data)> handler) {
		onRead = handler;
	}


	void SetOnSlaveWrite(Callback::Function<uint8()> handler) {
		onWrite = handler;
	}


	void SetOnSlaveStop(Callback::Function<void(bool wasRead)> handler) {
		onStop = handler;
	}


	void SetOnError(Callback::Function<void(Error errorType)> handler) {
		onError = handler;
	}


	// Makes HoldSlave return busy, as a port does when it cannot stretch the clock for this match. The transfer then goes on unheld.
	void SetHoldRefused(bool refused) {
		holdRefused = refused;
	}


	ResultStatus SetSlaveListen(bool mode) {
		listening = mode;
		return ResultStatus::ok;
	}


	bool SupportsSlaveHold() const {
		return supportsHold;
	}


	// Valid only inside the address-match callback. Outside it the port is busy, as the contract says.
	ResultStatus HoldSlave() {
		if (!inAddressMatch || holdRefused) {
			return ResultStatus::busy;
		}

		holdRequested = true;
		holdCount++;
		return ResultStatus::ok;
	}


	// Lets a held transfer go on: the match is replayed, and the rest of the transfer runs. Outside a held transfer it does nothing.
	ResultStatus ReleaseSlave() {
		if (!suspended) {
			return ResultStatus::ok;
		}

		suspended = false;
		addressDelivered = false;
		Run();
		return ResultStatus::ok;
	}


	// A master write of bytes, the first of which are the pointer when the slave takes one.
	void MasterWrite(std::span<const uint8> bytes) {
		transfer.clear();
		Segment segment;
		segment.writeBytes.assign(bytes.begin(), bytes.end());
		transfer.push_back(segment);
		StartTransfer();
	}


	// A master read of count bytes. The bytes the slave gave are returned; a held transfer returns the bytes given so far.
	std::vector<uint8> MasterRead(std::size_t count) {
		transfer.clear();
		Segment segment;
		segment.isRead = true;
		segment.readCount = count;
		transfer.push_back(segment);
		received.clear();
		StartTransfer();
		return received;
	}


	// A write of the pointer bytes, a repeated START, and a read of count bytes.
	std::vector<uint8> MasterWriteThenRead(std::span<const uint8> pointerBytes, std::size_t count) {
		transfer.clear();
		Segment write;
		write.writeBytes.assign(pointerBytes.begin(), pointerBytes.end());
		transfer.push_back(write);
		Segment read;
		read.isRead = true;
		read.readCount = count;
		transfer.push_back(read);
		received.clear();
		StartTransfer();
		return received;
	}


	// A master write of bytes that an adapter error ends: the bytes arrive, the error is raised, and no stop follows. The error is
	// OverUnderRun.
	void MasterWriteThenError(std::span<const uint8> bytes) {
		transfer.clear();
		Segment segment;
		segment.writeBytes.assign(bytes.begin(), bytes.end());
		segment.abortedByError = true;
		transfer.push_back(segment);
		StartTransfer();
	}


	// A probe: an address match with false, then a stop, with no data.
	void Probe() {
		transfer.clear();
		Segment segment;
		transfer.push_back(segment);
		StartTransfer();
	}


	// The number of address matches the slave held.
	uint32 HoldCount() const {
		return holdCount;
	}


	// The bytes the slave gave to the last master read. A held read gets its bytes when ReleaseSlave runs the rest of the transfer, so a
	// test reads them after the release.
	std::vector<uint8> ReceivedBytes() const {
		return received;
	}


private:
	void StartTransfer() {
		segmentIndex = 0;
		position = 0;
		addressDelivered = false;
		suspended = false;
		if (!listening) {
			transfer.clear();
			return;
		}
		Run();
	}


	// Runs the transfer from where it stands. It stops at a held address match and returns; ReleaseSlave calls it again.
	void Run() {
		while (segmentIndex < transfer.size()) {
			const Segment& segment = transfer[segmentIndex];
			if (!addressDelivered) {
				addressDelivered = true;
				holdRequested = false;
				inAddressMatch = true;
				if (onAddressMatch) {
					onAddressMatch(segment.isRead);
				}
				inAddressMatch = false;
				if (holdRequested) {
					suspended = true;
					return;
				}
			}

			if (segment.isRead) {
				while (position < segment.readCount) {
					uint8 data = 0xFFU;
					if (onWrite) {
						data = onWrite();
					}
					received.push_back(data);
					position++;
				}
			} else {
				while (position < segment.writeBytes.size()) {
					if (onRead) {
						onRead(segment.writeBytes[position]);
					}
					position++;
				}
			}

			// A stop ends the transfer only after its last segment. A repeated START between two segments has no stop. An aborted segment
			// raises the adapter's error in place of the stop.
			if (segmentIndex + 1 == transfer.size()) {
				if (segment.abortedByError) {
					if (onError) {
						onError(Error::OverUnderRun);
					}
				} else if (onStop) {
					onStop(segment.isRead);
				}
			}
			segmentIndex++;
			position = 0;
			addressDelivered = false;
		}
	}
};
