#pragma once
#include <Protocols/Vub/Link/I2cLinkWire.h>
#include <Protocols/Vub/LinkTraits.h>
#include <Protocols/Vub/Receiver.h>
#include <System/System.h>
#include <Utilities/Buffer/CopyBytes.h>
#include <Utilities/Callback/Function.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>
#include <type_traits>

namespace Vub {


// A packet link over the slave port of an I2C adapter (Periphery/Adapter/I2cAdapter.h). A device on another device's I2C bus answers the
// master's commands of the VUB I2C wire (I2cLinkWire.h). The link needs no hold and no clock stretching: the bytes a read returns are
// prepared before the master reads them, so the link runs on every slave port.
//
// The wire, as the master sees it. Every transaction starts with a command byte, which is the first byte of a write:
//   - status (0x01), then a read of 3 bytes: the pending packet's length as 2 bytes, little-endian, then the flags (bit 0 receiveFree);
//   - frame (0x02), then a read of the length: the pending packet;
//   - packet (0x03), then the packet, with its stop: 1 to MaxPacketBytes bytes;
//   - drop (0x04): lets the pending packet go, whatever it is.
// A read past the data, a frame read with nothing pending, and a read after an unknown command return 0xFF. The bytes of a write with an
// unknown command are ignored.
//
// The let-go rule. A packet lets go at a command byte, never at the end of a read. A frame read of the pending packet sets a flag at its
// match. The next command byte other than frame (status, packet, an unknown one) lets the packet go when the flag is set; drop lets it go
// always; a frame command keeps it, so a failed frame read is retried and gets the same bytes. The rule counts no bytes, so it holds on a
// port that fills its transmit buffer ahead, where the bytes a read takes are not the bytes the port served (the ESP32 and the nRF52 TWIS).
//
// Receiving. A packet write ends at its stop, or at a repeated START, which is the next address match of the port. Its packet goes to the
// receiver when the receiver has room (Room() above 0). A packet longer than MaxPacketBytes is dropped and counted as too long; a packet
// with no room is dropped and counted as no room. A write of the command alone has no packet and counts nothing. A write that the port ends
// with an error is dropped, and no count is kept, since no packet was received. A status read cut short changes nothing. A frame
// read cut short still sets the let-go flag at its match, so the packet goes at the next command byte other than frame; a retried frame read
// keeps it.
//
// Callbacks. The port's callbacks run in its interrupt. On the ESP32 the driver calls them from its ISR (Periphery/Adapter/Port/ESP32/Common/
// I2cAdapterESP.h:587, citing i2c_slave.h:163). The state that Send shares with them is changed in System::CriticalSection, and the link does not use the
// port's slave end-of-transfer callback. The port's callbacks are installed while the receiver is attached, and an empty receiver stops
// the listen first, then removes them, as StopSlaveListen requires (Periphery/Adapter/I2cAdapter.h:370).
//
// The ready line of the pin constructor is asserted while a packet is pending: from Send until the packet lets go. The caller configures
// it as an output; the link drives it false when it is made.
//
// MaxPacketBytes is the largest packet, on both ends: the side that cannot take a packet of the other's size drops it and counts it. The
// link holds two buffers of MaxPacketBytes, one for the packet it sends and one for the packet it receives.
template<typename Port, std::size_t MaxPacketBytes = 64, typename Pin = void>
class I2cSlaveLink {
	static_assert(MaxPacketBytes > 0 && MaxPacketBytes <= 0xFFFF, "a packet of the I2C slave link holds 1 to 65535 bytes, since its length is 2 bytes");

public:
	static constexpr LinkTraits traits = LinkTraits().Framed().MaxPacket(MaxPacketBytes).HalfDuplex().Starts(Initiator::Polled);


private:
	static constexpr uint8 statusByte = static_cast<uint8>(I2cLinkCommand::Status);
	static constexpr uint8 frameByte = static_cast<uint8>(I2cLinkCommand::Frame);
	static constexpr uint8 packetByte = static_cast<uint8>(I2cLinkCommand::Packet);
	static constexpr uint8 dropByte = static_cast<uint8>(I2cLinkCommand::Drop);

	Port* port;
	Pin* readyLine = nullptr;
	Receiver receiver;
	ResultStatus receiveStatus = ResultStatus::ok;

	// Shared with Send. Only Send sets pending, and only the port's callbacks clear it, so Send may check it outside a critical section and
	// copy into pendingPacket while nothing is pending. The frame flag of the wire's let-go rule is frameServed.
	std::array<uint8, MaxPacketBytes> pendingPacket{};
	volatile std::size_t pendingLength = 0;
	volatile bool pending = false;
	volatile bool frameServed = false;

	// The port's callbacks. The command of the open write, or the last one, is what the reads serve; a status read's bytes are the snapshot
	// taken at its match.
	std::array<uint8, MaxPacketBytes> receivedPacket{};
	std::array<uint8, i2cLinkStatusBytes> statusSnapshot{};
	uint8 selectedCommand = statusByte;
	bool writeOpen = false;
	bool writeTooLong = false;
	std::size_t writePosition = 0;
	std::size_t writeLength = 0;
	std::size_t readPosition = 0;
	bool readServesFrame = false;
	volatile uint32 droppedTooLong = 0;
	volatile uint32 droppedNoRoom = 0;


public:
	// The link's ready line is not driven: the link is made with the port, and the port's listen starts only with a receiver.
	explicit I2cSlaveLink(Port& slavePort) requires std::is_void_v<Pin> : port(&slavePort) {
	}


	// A link with a ready line drives it false, since no packet is pending yet.
	template<typename LinePin = Pin> requires (!std::is_void_v<LinePin>)
	I2cSlaveLink(Port& slavePort, LinePin& line) : port(&slavePort), readyLine(&line) {
		SetReadyLine(false);
	}


	// The port's callbacks capture this link, so a link that still has a receiver stops the listen and removes them when it goes.
	~I2cSlaveLink() {
		if (receiver.Attached()) {
			SetReceiver(Receiver());
		}
	}


	// The port's callbacks capture this link, so it stays where it is.
	I2cSlaveLink(const I2cSlaveLink&) = delete;


	I2cSlaveLink& operator=(const I2cSlaveLink&) = delete;


	// The stack gives its receiver here in its constructor, and an empty one in its destructor. An attached receiver installs the port's
	// callbacks, then starts the listen; the listen's status is kept in ReceiveStatus(). An empty one stops the listen first, then removes the
	// callbacks, then clears the receiver. So no callback reaches the link once this returns.
	void SetReceiver(Receiver value) {
		if (value.Attached()) {
			SetReceiverValue(value);
			ResetInterruptState();
			InstallCallbacks();
			receiveStatus = port->SetSlaveListen(true);
			return;
		}

		receiveStatus = port->SetSlaveListen(false);
		RemoveCallbacks();
		SetReceiverValue(value);
	}


	// The status of the last SetReceiver: ok, or the status the port refused the listen with.
	ResultStatus ReceiveStatus() const {
		return receiveStatus;
	}


	// True when no packet is pending, so the next Send is taken.
	bool Ready() const {
		return !pending;
	}


	// Makes the packet the pending one, for the master's frame reads. A packet of 0 bytes or more than MaxPacketBytes is refused with
	// invalidParameter. While a packet is pending, Send is busy and the stack keeps its packet.
	ResultStatus Send(std::span<const uint8> packet) {
		if (packet.empty() || packet.size() > MaxPacketBytes) {
			return ResultStatus::invalidParameter;
		}

		if (pending) {
			return ResultStatus::busy;
		}

		CopyBytes(pendingPacket.data(), packet.data(), packet.size());

		System::CriticalSection(true);
		pendingLength = packet.size();
		frameServed = false;
		pending = true;
		SetReadyLine(true);
		System::CriticalSection(false);
		return ResultStatus::ok;
	}


	// The packets the link dropped since it was made: a packet write longer than MaxPacketBytes, and a packet write that found no room.
	uint32 DroppedTooLong() const {
		return droppedTooLong;
	}


	uint32 DroppedNoRoom() const {
		return droppedNoRoom;
	}


private:
	// The receiver is read in the port's interrupt, so it is written in a critical section.
	void SetReceiverValue(Receiver value) {
		System::CriticalSection(true);
		receiver = value;
		System::CriticalSection(false);
	}


	// The state an attach starts from: after a listen starts, the selected command is status, and no write is open.
	void ResetInterruptState() {
		selectedCommand = statusByte;
		writeOpen = false;
		readServesFrame = false;
	}


	void InstallCallbacks() {
		port->SetOnSlaveAddressMatch([this](bool isRead) {
			OnAddressMatch(isRead);
		});
		port->SetOnSlaveRead([this](uint8 data) {
			OnWriteByte(data);
		});
		port->SetOnSlaveWrite([this]() -> uint8 {
			return OnReadByte();
		});
		port->SetOnSlaveStop([this](bool wasRead) {
			OnStop(wasRead);
		});
		port->SetOnError([this](typename Port::Error) {
			OnError();
		});
	}


	void RemoveCallbacks() {
		port->SetOnSlaveAddressMatch(nullptr);
		port->SetOnSlaveRead(nullptr);
		port->SetOnSlaveWrite(nullptr);
		port->SetOnSlaveStop(nullptr);
		port->SetOnError(nullptr);
	}


	// The ready line is driven in the critical section that changes pending, so a Send and a let-go cannot leave it out of step.
	void SetReadyLine([[maybe_unused]] bool value) {
		if constexpr (!std::is_void_v<Pin>) {
			readyLine->SetState(value);
		}
	}


	// A match ends the open write, as a repeated START does. A read's match takes the status snapshot, or the frame flag; a write's match
	// opens a write.
	void OnAddressMatch(bool isRead) {
		EndWrite();
		if (isRead) {
			BeginRead();
		} else {
			OpenWrite();
		}
	}


	void OpenWrite() {
		writeOpen = true;
		writePosition = 0;
		writeLength = 0;
		writeTooLong = false;
	}


	void BeginRead() {
		readPosition = 0;
		readServesFrame = false;
		if (selectedCommand == statusByte) {
			TakeStatusSnapshot();
		} else if (selectedCommand == frameByte) {
			System::CriticalSection(true);
			readServesFrame = pending;
			if (pending) {
				frameServed = true;
			}
			System::CriticalSection(false);
		}
	}


	// The status: the pending length (0 when none is pending), and receiveFree while the receiver has room.
	void TakeStatusSnapshot() {
		std::size_t length = 0;
		System::CriticalSection(true);
		if (pending) {
			length = pendingLength;
		}
		System::CriticalSection(false);

		uint8 flags = 0;
		if (receiver.Room() > 0) {
			flags = i2cLinkReceiveFree;
		}

		statusSnapshot[0] = static_cast<uint8>(length & 0xFFU);
		statusSnapshot[1] = static_cast<uint8>((length >> 8U) & 0xFFU);
		statusSnapshot[2] = flags;
	}


	// A byte of a write: the first is the command, and the rest of a packet write are the packet's bytes. A packet past MaxPacketBytes marks
	// the write too long.
	void OnWriteByte(uint8 data) {
		if (!writeOpen) {
			return;
		}

		if (writePosition == 0) {
			OnCommand(data);
		} else if (selectedCommand == packetByte) {
			if (writeLength < MaxPacketBytes) {
				receivedPacket[writeLength] = data;
				writeLength++;
			} else {
				writeTooLong = true;
			}
		}

		writePosition++;
	}


	// Selects what the reads serve, and applies the let-go rule: a frame command keeps the packet, drop lets it go, and any other command
	// lets it go when a frame read of it was served.
	void OnCommand(uint8 command) {
		selectedCommand = command;
		if (command == frameByte) {
			return;
		}

		if (command == dropByte || frameServed) {
			LetGo();
		}
	}


	void LetGo() {
		System::CriticalSection(true);
		if (pending) {
			pending = false;
			frameServed = false;
			SetReadyLine(false);
		}
		System::CriticalSection(false);
	}


	// Ends the open write. A packet write with at least one packet byte goes to the receiver; a write too long or with no room is dropped
	// and counted. Any other write has no packet and counts nothing.
	void EndWrite() {
		if (!writeOpen) {
			return;
		}

		writeOpen = false;
		if (selectedCommand != packetByte || writeLength == 0) {
			return;
		}

		if (writeTooLong) {
			droppedTooLong = droppedTooLong + 1;
			return;
		}

		if (receiver.Room() == 0) {
			droppedNoRoom = droppedNoRoom + 1;
			return;
		}

		receiver.FeedPacket(std::span<const uint8>(receivedPacket.data(), writeLength));
	}


	void OnStop(bool wasRead) {
		if (!wasRead) {
			EndWrite();
		}
	}


	// An error ends the open write, and nothing is counted: the packet was not received.
	void OnError() {
		writeOpen = false;
	}


	// The byte a read returns: the status snapshot, or the pending packet for a frame read, and 0xFF past the data.
	uint8 OnReadByte() {
		uint8 data = i2cLinkFillByte;
		if (selectedCommand == statusByte) {
			if (readPosition < i2cLinkStatusBytes) {
				data = statusSnapshot[readPosition];
			}
		} else if (selectedCommand == frameByte && readServesFrame && readPosition < pendingLength) {
			data = pendingPacket[readPosition];
		}

		readPosition++;
		return data;
	}
};

}
