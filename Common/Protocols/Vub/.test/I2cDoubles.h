#pragma once
#include <VHAL.h>
#include <Protocols/Vub/Receiver.h>
#include <Utilities/Callback/Function.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <initializer_list>
#include <span>
#include <vector>


// Host stand-ins for the I2C ports and the bus that joins them, for the tests of the VUB I2C links. The slave port models five slave
// callbacks: onSlaveAddressMatch, onSlaveRead, onSlaveWrite, onSlaveStop and onError. It does not model onSlaveEndTransfer, which a real
// port calls after each stop (Periphery/Adapter/I2cAdapter.h:71); the VUB slave link uses none of it and must not rely on it. The order
// of the five modelled callbacks follows .wiki/Periphery/Adapter/I2cAdapter.md:131-137: a write is an address match with false, the
// bytes, and a stop with false; a read is an address match with true, the bytes the slave gives, and a stop with true; a repeated START
// has no stop before its address match. The bus runs one transfer at a time. Every slave callback and every master end runs with
// simInterruptContext set, so System::IsInterrupt answers as it does on a port.


enum class FakeI2cError : uint8 { None, SlaveAddressMatch, Busy, ArbitrationLost, OverUnderRun, AcknowledgeFailure, MisplacedStartStop };


// A fault applies to the next transfer the bus runs, and afterBytes counts the bytes of the phase it is in: the master's bytes of the write
// phase for WriteNack and WriteError, the bytes the slave gives for the read faults. A fault of the other phase is not applied, so a
// write-only transfer runs clean under a read fault, and a read with no write phase runs clean under a write fault.
enum class FakeI2cFault : uint8 { None, AddressNack, WriteNack, WriteError, ReadError, ReadCutShort, CorruptRead };


class FakeI2cBus;
class FakeI2cMasterPort;


// Marks the calls of a callback as an interrupt for the length of the scope, as the port does for System::IsInterrupt.
class FakeI2cInterruptScope {
public:
	FakeI2cInterruptScope() {
		simInterruptContext = true;
	}


	~FakeI2cInterruptScope() {
		simInterruptContext = false;
	}


	FakeI2cInterruptScope(const FakeI2cInterruptScope&) = delete;
	FakeI2cInterruptScope& operator=(const FakeI2cInterruptScope&) = delete;
};


// A slave port: the setters of the slave contract, the listen, and the direct drive that the test runs as the interrupts of a transfer. The
// bus calls the Deliver functions for the transfers it runs. No callback is given while the port is not listening.
class FakeI2cSlavePort {
	friend class FakeI2cBus;

public:
	using Error = FakeI2cError;


	// The result of SetSlaveListen when it turns on, and whether the port listens. The counts are the calls of each turn. The two flags tell
	// whether ALL five slave callbacks were installed at the last turn on and at the last turn off; HasCallbacks is true when ANY is.
	ResultStatus listenResult = ResultStatus::ok;
	bool listening = false;
	uint32 listenOnCalls = 0;
	uint32 listenOffCalls = 0;
	bool callbacksAtListenOn = false;
	bool callbacksAtListenOff = false;

	// At a read's match, onSlaveWrite is called this many times before the master takes a byte. After that, one call for each byte the
	// master takes beyond them. Bytes the master does not take are thrown away.
	std::size_t fillAheadBytes = 0;

	// The number of onSlaveWrite calls so far, counted whether or not a callback is installed.
	uint32 slaveWriteCalls = 0;


private:
	Callback::Function<void(bool isRead)> onAddressMatch;
	Callback::Function<void(uint8 data)> onRead;
	Callback::Function<uint8()> onWrite;
	Callback::Function<void(bool wasRead)> onStop;
	Callback::Function<void(Error error)> onError;


public:
	// Replaces the slave callbacks while an interrupt may run, as I2cAdapter's setters do.
	void SetOnSlaveAddressMatch(Callback::Function<void(bool isRead)> handler) {
		System::CriticalSection(true);
		onAddressMatch = handler;
		System::CriticalSection(false);
	}


	void SetOnSlaveRead(Callback::Function<void(uint8 data)> handler) {
		System::CriticalSection(true);
		onRead = handler;
		System::CriticalSection(false);
	}


	void SetOnSlaveWrite(Callback::Function<uint8()> handler) {
		System::CriticalSection(true);
		onWrite = handler;
		System::CriticalSection(false);
	}


	void SetOnSlaveStop(Callback::Function<void(bool wasRead)> handler) {
		System::CriticalSection(true);
		onStop = handler;
		System::CriticalSection(false);
	}


	void SetOnError(Callback::Function<void(Error error)> handler) {
		System::CriticalSection(true);
		onError = handler;
		System::CriticalSection(false);
	}


	// Turns the listen on or off. Turning on returns listenResult, and the port listens only when that is ok. callbacksAtListenOn and
	// callbacksAtListenOff record whether all five slave callbacks were installed at that turn.
	ResultStatus SetSlaveListen(bool mode) {
		if (mode) {
			listenOnCalls++;
			callbacksAtListenOn = AllCallbacksInstalled();
			listening = listenResult == ResultStatus::ok;
			return listenResult;
		}

		listenOffCalls++;
		callbacksAtListenOff = AllCallbacksInstalled();
		listening = false;
		return ResultStatus::ok;
	}


	// True when any of the five slave callbacks is installed, so a detach that clears only some of them is seen.
	bool HasCallbacks() const {
		return static_cast<bool>(onAddressMatch) || static_cast<bool>(onRead) || static_cast<bool>(onWrite) || static_cast<bool>(onStop)
			|| static_cast<bool>(onError);
	}


	// The master's write of bytes to this port, run as the interrupts of the transfer: an address match with false, a byte for each, and
	// a stop with false when stop is set.
	void Write(std::span<const uint8> bytes, bool stop = true) {
		if (!listening) {
			return;
		}

		DeliverAddressMatch(false);
		for (uint8 byte : bytes) {
			DeliverRead(byte);
		}

		if (stop) {
			DeliverStop(false);
		}
	}


	void Write(std::initializer_list<uint8> bytes, bool stop = true) {
		Write(std::span<const uint8>(bytes.begin(), bytes.size()), stop);
	}


	// The master's read of count bytes: an address match with true, the bytes the slave gives, and a stop with true when stop is set. The
	// bytes the master takes are returned.
	std::vector<uint8> Read(std::size_t count, bool stop = true) {
		std::vector<uint8> bytes;
		if (!listening) {
			return bytes;
		}

		DeliverAddressMatch(true);
		bytes = TakeReadBytes(count);
		if (stop) {
			DeliverStop(true);
		}

		return bytes;
	}


	void Stop(bool wasRead) {
		if (listening) {
			DeliverStop(wasRead);
		}
	}


	void RaiseError(Error error) {
		if (listening) {
			DeliverError(error);
		}
	}


private:
	// True when all five slave callbacks are installed: the state the listen turns are recorded with.
	bool AllCallbacksInstalled() const {
		return static_cast<bool>(onAddressMatch) && static_cast<bool>(onRead) && static_cast<bool>(onWrite) && static_cast<bool>(onStop)
			&& static_cast<bool>(onError);
	}


	void DeliverAddressMatch(bool isRead) {
		FakeI2cInterruptScope scope;
		if (onAddressMatch) {
			onAddressMatch(isRead);
		}
	}


	void DeliverRead(uint8 data) {
		FakeI2cInterruptScope scope;
		if (onRead) {
			onRead(data);
		}
	}


	// What the slave gives for one byte. Without an onSlaveWrite the slave gives 0xFF, as a bus with no data does.
	uint8 DeliverWrite() {
		FakeI2cInterruptScope scope;
		slaveWriteCalls++;
		if (onWrite) {
			return onWrite();
		}

		return 0xFF;
	}


	void DeliverStop(bool wasRead) {
		FakeI2cInterruptScope scope;
		if (onStop) {
			onStop(wasRead);
		}
	}


	void DeliverError(Error error) {
		FakeI2cInterruptScope scope;
		if (onError) {
			onError(error);
		}
	}


	// The bytes a master takes from a read of count bytes. The fillAheadBytes bytes are taken from the slave first, so onSlaveWrite runs
	// for them before the master's first byte; each byte beyond them is one more call.
	std::vector<uint8> TakeReadBytes(std::size_t count) {
		std::vector<uint8> ahead;
		for (std::size_t index = 0; index < fillAheadBytes; index++) {
			ahead.push_back(DeliverWrite());
		}

		std::vector<uint8> taken;
		for (std::size_t index = 0; index < count; index++) {
			if (index < ahead.size()) {
				taken.push_back(ahead[index]);
			} else {
				taken.push_back(DeliverWrite());
			}
		}

		return taken;
	}
};


// The bus that joins the ports. A started transfer is pending until Run runs it on the wire; its end is held until ReportEnd reports it to
// the master. Step runs and reports a pending transfer at once.
class FakeI2cBus {
	friend class FakeI2cMasterPort;

public:
	// The number of transfers the bus has run.
	uint32 transfers = 0;


	// The number of times a fault of this kind changed a transfer. A fault whose phase the transfer does not have, or that the transfer
	// does not reach, is not counted: it runs clean.
	uint32 AppliedFaults(FakeI2cFault fault) const {
		return appliedFaults[static_cast<std::size_t>(fault)];
	}


private:
	static constexpr std::size_t faultKinds = 7U;
	static_assert(static_cast<std::size_t>(FakeI2cFault::CorruptRead) + 1U == faultKinds, "faultKinds must cover every FakeI2cFault");
	std::array<uint32, faultKinds> appliedFaults{};


	void CountApplied(FakeI2cFault fault) {
		appliedFaults[static_cast<std::size_t>(fault)]++;
	}


	struct Attachment {
		uint8 address = 0;
		FakeI2cSlavePort* slave = nullptr;
	};


	struct Transfer {
		FakeI2cMasterPort* master = nullptr;
		uint8 device = 0;
		uint16 address = 0;
		uint8 addressSize = 0;
		uint8* data = nullptr;
		uint32 size = 0;
		bool isRead = false;
	};


	static constexpr std::size_t maxSlaves = 4U;
	std::array<Attachment, maxSlaves> slaves{};
	std::size_t slaveCount = 0;
	FakeI2cFault injectedFault = FakeI2cFault::None;
	std::size_t injectedAfterBytes = 0;
	bool pendingActive = false;
	bool endHeld = false;
	FakeI2cError endError = FakeI2cError::None;
	Transfer current;


public:
	// Attaches a slave at an address, up to four slaves. A fifth is an abort of the test.
	void AttachSlave(uint8 address, FakeI2cSlavePort& slave) {
		if (slaveCount == maxSlaves) {
			System::Abort("the fake I2C bus holds four slaves", __FILE__, __LINE__);
		}

		slaves[slaveCount].address = address;
		slaves[slaveCount].slave = &slave;
		slaveCount++;
	}


	void InjectFault(FakeI2cFault fault, std::size_t afterBytes = 0) {
		injectedFault = fault;
		injectedAfterBytes = afterBytes;
	}


	bool Pending() const {
		return pendingActive;
	}


	bool EndHeld() const {
		return endHeld;
	}


	// Runs the pending transfer on the wire. Its end is held until ReportEnd.
	void Run() {
		if (!pendingActive) {
			return;
		}

		pendingActive = false;
		transfers++;
		FakeI2cFault fault = injectedFault;
		std::size_t afterBytes = injectedAfterBytes;
		injectedFault = FakeI2cFault::None;
		injectedAfterBytes = 0;

		FakeI2cSlavePort* slave = FindListening(current.device);
		if (slave == nullptr || fault == FakeI2cFault::AddressNack) {
			if (fault == FakeI2cFault::AddressNack) {
				CountApplied(fault);
			}

			SetEnd(FakeI2cError::AcknowledgeFailure);
			return;
		}

		if (!RunWritePhase(*slave, fault, afterBytes)) {
			return;
		}

		RunReadPhase(*slave, fault, afterBytes);
	}


	// Reports the held end to the master, as an interrupt. The hold is cleared first, so the master may start the next transfer.
	void ReportEnd();


	// Runs and reports the pending transfer. Does nothing when no transfer is pending.
	void Step() {
		if (pendingActive) {
			Run();
			ReportEnd();
		}
	}


private:
	ResultStatus BeginTransfer(
		FakeI2cMasterPort* master,
		uint8 device,
		uint16 address,
		uint8 addressSize,
		uint8* data,
		uint32 size,
		bool isRead
	) {
		if (pendingActive || endHeld) {
			return ResultStatus::busy;
		}

		current.master = master;
		current.device = device;
		current.address = address;
		current.addressSize = addressSize;
		current.data = data;
		current.size = size;
		current.isRead = isRead;
		pendingActive = true;
		return ResultStatus::ok;
	}


	// Drops the transfer and the held end of a master, when the master's callbacks were raised by hand.
	void Forget(FakeI2cMasterPort* master) {
		if (current.master != master) {
			return;
		}

		pendingActive = false;
		endHeld = false;
	}


	void SetEnd(FakeI2cError error) {
		endHeld = true;
		endError = error;
	}


	FakeI2cSlavePort* FindListening(uint8 address) const {
		for (std::size_t index = 0; index < slaveCount; index++) {
			if (slaves[index].address == address && slaves[index].slave->listening) {
				return slaves[index].slave;
			}
		}

		return nullptr;
	}


	// The address bytes, most significant first, and for a write the data bytes after them.
	std::vector<uint8> WriteBytesOf() const {
		std::vector<uint8> bytes;
		for (uint8 index = 0; index < current.addressSize; index++) {
			uint32 shift = 8U * static_cast<uint32>(current.addressSize - 1 - index);
			uint8 byte = 0;
			if (shift < 16U) {
				byte = static_cast<uint8>(current.address >> shift);
			}

			bytes.push_back(byte);
		}

		if (!current.isRead && current.data != nullptr) {
			for (uint32 index = 0; index < current.size; index++) {
				bytes.push_back(current.data[index]);
			}
		}

		return bytes;
	}


	// Runs the write phase: the match with false, and the bytes the master sends. Returns true when the transfer goes on to a read phase,
	// and false when the phase has ended the transfer.
	bool RunWritePhase(FakeI2cSlavePort& slave, FakeI2cFault fault, std::size_t afterBytes) {
		if (current.isRead && current.addressSize == 0) {
			return true;
		}

		bool writeFault = fault == FakeI2cFault::WriteNack || fault == FakeI2cFault::WriteError;
		std::vector<uint8> writeBytes = WriteBytesOf();
		std::size_t writeCount = writeBytes.size();
		if (writeFault && afterBytes < writeCount) {
			writeCount = afterBytes;
		}

		slave.DeliverAddressMatch(false);
		for (std::size_t index = 0; index < writeCount; index++) {
			slave.DeliverRead(writeBytes[index]);
		}

		if (writeFault) {
			CountApplied(fault);
			if (fault == FakeI2cFault::WriteNack) {
				slave.DeliverStop(false);
				SetEnd(FakeI2cError::AcknowledgeFailure);
			} else {
				slave.DeliverError(FakeI2cError::MisplacedStartStop);
				SetEnd(FakeI2cError::MisplacedStartStop);
			}

			return false;
		}

		if (!current.isRead) {
			slave.DeliverStop(false);
			SetEnd(FakeI2cError::None);
			return false;
		}

		return true;
	}


	// Runs the read phase: the match with true with no stop before it, the bytes the slave gives, and the stop or the error that ends it.
	void RunReadPhase(FakeI2cSlavePort& slave, FakeI2cFault fault, std::size_t afterBytes) {
		bool cutsRead = fault == FakeI2cFault::ReadError || fault == FakeI2cFault::ReadCutShort;
		std::size_t readCount = current.size;
		std::size_t readCut = readCount;
		if (cutsRead && afterBytes < readCount) {
			readCut = afterBytes;
		}

		slave.DeliverAddressMatch(true);
		std::vector<uint8> served = slave.TakeReadBytes(readCut);
		for (std::size_t index = 0; index < readCut && current.data != nullptr; index++) {
			current.data[index] = served[index];
		}

		if (fault == FakeI2cFault::ReadError) {
			CountApplied(fault);
			slave.DeliverError(FakeI2cError::MisplacedStartStop);
			SetEnd(FakeI2cError::MisplacedStartStop);
			return;
		}

		if (fault == FakeI2cFault::ReadCutShort) {
			CountApplied(fault);
			slave.DeliverStop(true);
			SetEnd(FakeI2cError::OverUnderRun);
			return;
		}

		if (fault == FakeI2cFault::CorruptRead && afterBytes < readCount && current.data != nullptr) {
			CountApplied(fault);
			current.data[afterBytes] = static_cast<uint8>(current.data[afterBytes] ^ 0xFFU);
		}

		slave.DeliverStop(true);
		SetEnd(FakeI2cError::None);
	}
};


// A master port on a bus. A start returns busy while the port has a transfer that has not ended, or while the bus has one. The test side
// sees each start, and can refuse one or let one end inside its own call.
class FakeI2cMasterPort {
	friend class FakeI2cBus;

public:
	using Error = FakeI2cError;


	// refuseWith is what a start returns when it is not ok (and starts nothing). endInsideCall runs the transfer, and ends it, before a start
	// returns. starts counts every start call; the last* fields and lastWritten hold the arguments of the last call (lastWritten is the bytes
	// of a write, and empty for a read).
	ResultStatus refuseWith = ResultStatus::ok;
	bool endInsideCall = false;
	uint32 starts = 0;
	uint8 lastDevice = 0;
	uint16 lastAddress = 0;
	uint8 lastAddressSize = 0;
	uint32 lastSize = 0;
	bool lastWasRead = false;
	std::vector<uint8> lastWritten;


private:
	FakeI2cBus& bus;
	Callback::Function<void()> onComplete;
	Callback::Function<void(Error error)> onError;
	bool running = false;


public:
	explicit FakeI2cMasterPort(FakeI2cBus& attachedBus) : bus(attachedBus) {
	}


	// Replaces the callbacks while an interrupt may run, as I2cAdapter's setters do.
	void SetOnComplete(Callback::Function<void()> handler) {
		System::CriticalSection(true);
		onComplete = handler;
		System::CriticalSection(false);
	}


	void SetOnError(Callback::Function<void(Error error)> handler) {
		System::CriticalSection(true);
		onError = handler;
		System::CriticalSection(false);
	}


	bool HasOnComplete() const {
		return static_cast<bool>(onComplete);
	}


	bool HasOnError() const {
		return static_cast<bool>(onError);
	}


	ResultStatus WriteByteArrayAsync(uint8 device, uint16 address, uint8 addressSize, uint8* data, uint32 size) {
		return Start(device, address, addressSize, data, size, false);
	}


	ResultStatus ReadByteArrayAsync(uint8 device, uint16 address, uint8 addressSize, uint8* data, uint32 size) {
		return Start(device, address, addressSize, data, size, true);
	}


	// Ends the transfer of this port as an interrupt, as a port does. A transfer the bus still holds is forgotten, so it does not end twice.
	void RaiseComplete() {
		bus.Forget(this);
		DeliverEnd(FakeI2cError::None);
	}


	void RaiseError(Error error) {
		bus.Forget(this);
		DeliverEnd(error);
	}


private:
	ResultStatus Start(uint8 device, uint16 address, uint8 addressSize, uint8* data, uint32 size, bool isRead) {
		starts++;
		lastDevice = device;
		lastAddress = address;
		lastAddressSize = addressSize;
		lastSize = size;
		lastWasRead = isRead;
		lastWritten.clear();
		if (!isRead && data != nullptr) {
			lastWritten.assign(data, data + size);
		}

		if (refuseWith != ResultStatus::ok) {
			return refuseWith;
		}

		if (running) {
			return ResultStatus::busy;
		}

		ResultStatus status = bus.BeginTransfer(
			this,
			device,
			address,
			addressSize,
			data,
			size,
			isRead
		);
		if (status != ResultStatus::ok) {
			return status;
		}

		running = true;
		if (endInsideCall) {
			bus.Step();
		}

		return ResultStatus::ok;
	}


	void DeliverEnd(Error error) {
		FakeI2cInterruptScope scope;
		running = false;
		if (error == FakeI2cError::None) {
			if (onComplete) {
				onComplete();
			}
		} else if (onError) {
			onError(error);
		}
	}
};


inline void FakeI2cBus::ReportEnd() {
	if (!endHeld) {
		return;
	}

	endHeld = false;
	current.master->DeliverEnd(endError);
}


// Serves the registers of a slave in the layout of the VUB I2C wire: a write's byte 0 is the command, and the reads after 0x01 are the
// 3-byte status, after 0x02 the frame, and after anything else 0xFF. The packets are the bytes after each 0x03 of a write.
class ScriptedI2cSlave {
public:
	// Recorded: byte 0 of each write, and the bytes after each packet command (0x03) of a write.
	std::vector<uint8> commands;
	std::vector<std::vector<uint8>> packets;


private:
	static constexpr uint8 statusCommand = 0x01;
	static constexpr uint8 frameCommand = 0x02;
	static constexpr uint8 packetCommand = 0x03;
	std::array<uint8, 3> status{};
	std::vector<uint8> frame;
	uint8 currentCommand = 0;
	std::size_t writePosition = 0;
	std::size_t readPosition = 0;


public:
	// Installs the callbacks on the port and turns its listen on. The scripted slave takes no action at a stop or an error.
	explicit ScriptedI2cSlave(FakeI2cSlavePort& port) {
		port.SetOnSlaveAddressMatch([this](bool isRead) {
			OnAddressMatch(isRead);
		});
		port.SetOnSlaveRead([this](uint8 data) {
			OnWriteByte(data);
		});
		port.SetOnSlaveWrite([this]() -> uint8 {
			return OnReadByte();
		});
		port.SetOnSlaveStop([](bool) {
		});
		port.SetOnError([](FakeI2cError) {
		});
		port.SetSlaveListen(true);
	}


	ScriptedI2cSlave(const ScriptedI2cSlave&) = delete;
	ScriptedI2cSlave& operator=(const ScriptedI2cSlave&) = delete;


	// The 16-bit length, little-endian, then the flags.
	void SetStatus(uint16 length, uint8 flags) {
		status[0] = static_cast<uint8>(length & 0xFFU);
		status[1] = static_cast<uint8>(length >> 8U);
		status[2] = flags;
	}


	void SetFrame(std::span<const uint8> bytes) {
		frame.assign(bytes.begin(), bytes.end());
	}


	void SetFrame(std::initializer_list<uint8> bytes) {
		frame.assign(bytes.begin(), bytes.end());
	}


private:
	void OnAddressMatch(bool isRead) {
		if (isRead) {
			readPosition = 0;
		} else {
			writePosition = 0;
		}
	}


	void OnWriteByte(uint8 data) {
		if (writePosition == 0) {
			currentCommand = data;
			commands.push_back(data);
			if (data == packetCommand) {
				packets.emplace_back();
			}
		} else if (currentCommand == packetCommand) {
			packets.back().push_back(data);
		}

		writePosition++;
	}


	uint8 OnReadByte() {
		uint8 data = 0xFF;
		if (currentCommand == statusCommand && readPosition < status.size()) {
			data = status[readPosition];
		} else if (currentCommand == frameCommand && readPosition < frame.size()) {
			data = frame[readPosition];
		}

		readPosition++;
		return data;
	}
};


// The ready line of a link under test: its state, and the number of times it was set.
struct FakeReadyLine {
	bool state = false;
	uint32 sets = 0;

	void SetState(bool value) {
		state = value;
		sets++;
	}


	bool GetState() {
		return state;
	}
};


// What a packet receiver was given: each packet's bytes, and the room it reports. The room does not count down.
struct PacketRecord {
	std::vector<std::vector<uint8>> packets;
	std::size_t room = 4;
};


inline void FeedPacketIntoPacketRecord(void* owner, std::span<const uint8> packet) {
	PacketRecord* record = static_cast<PacketRecord*>(owner);
	record->packets.emplace_back(packet.begin(), packet.end());
}


inline std::size_t RoomOfPacketRecord(void* owner) {
	PacketRecord* record = static_cast<PacketRecord*>(owner);
	return record->room;
}


// A receiver that writes its packets into record. It takes no bytes of a byte-stream link.
inline Vub::Receiver PacketRecordReceiver(PacketRecord& record) {
	return Vub::Receiver(&record, nullptr, &FeedPacketIntoPacketRecord, &RoomOfPacketRecord);
}
