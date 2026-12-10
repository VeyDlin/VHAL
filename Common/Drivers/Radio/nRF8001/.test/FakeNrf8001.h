#pragma once
#include <VHAL.h>
#include <cstddef>
#include <vector>


// A simulated nRF8001 behind the SPI bus and the three pins of the ACI transport. The model follows the protocol the headers state:
//   - REQN low makes RDYN low (the chip is ready); RDYN is also low while an event waits for the host.
//   - One exchange is two WriteReadArray calls: the first carries the length and the first byte of the command, the second the
//     rest. The event goes out in the same bytes: byte 1 of the reply is the length of the event, the event follows from byte 2.
//   - A command is taken when REQN goes high, and its responses are queued as events.
//   - RESET low, then high, starts the chip in setup mode and sends a device started event.
// The setup is checked against a bitwise CRC-16/CCITT-FALSE, written here from the definition and not from the adapter's code: a
// setup with a wrong CRC is refused with an error status, so a started adapter has sent a valid setup.
//
// The chip records what it receives (setupMessages, commandFrames, sentPackets, writtenChunks, setLocalData) so the tests can check
// the bytes. The helpers push the events the chip raises by itself (connect, disconnect, pipe status, credit, writes, bond).
class FakeNrf8001;


class FakePin : public AGPIO {
public:
	enum class Role : uint8 {
		Request,
		Ready,
		Reset
	};

	FakePin(FakeNrf8001 &chipRef, Role pinRole);

	// The parameters of the last SetParameters(), so the tests can see the mode the driver configured.
	Parameters configured;

	ResultStatus SetParameters(Parameters parameters) override;
	void Set() override;
	void Reset() override;
	bool GetState() override;

	// The edge of the pin, as the port's IrqHandler() gives it: the callback runs only in an interrupt mode.
	void RaiseInterrupt();

private:
	FakeNrf8001 &chip;
	Role role;
};


// The reference CRC-16/CCITT-FALSE, bit by bit: polynomial 0x1021, the seed given, no reflection, no final xor.
inline uint16 ReferenceCrc16(uint16 seed, const uint8 *data, std::size_t length) {
	uint16 crc = seed;
	for (std::size_t index = 0; index < length; index++) {
		crc = static_cast<uint16>(crc ^ (static_cast<uint16>(data[index]) << 8));
		for (uint8 bit = 0; bit < 8; bit++) {
			if ((crc & 0x8000U) != 0) {
				crc = static_cast<uint16>((crc << 1) ^ 0x1021U);
			} else {
				crc = static_cast<uint16>(crc << 1);
			}
		}
	}
	return crc;
}


class FakeNrf8001 : public ASPI {
public:
	static constexpr uint8 totalCredit = 3;
	static constexpr uint8 statusContinue = 0x01;
	static constexpr uint8 statusComplete = 0x02;
	static constexpr uint8 statusRefused = 0x80;
	static constexpr uint8 statusAdvertisingTimeout = 0x93;

	// Frames received, each one with its length byte first.
	std::vector<std::vector<uint8>> setupMessages;
	std::vector<std::vector<uint8>> commandFrames;
	// [pipe, data...] of each send and of each set local data.
	std::vector<std::vector<uint8>> sentPackets;
	std::vector<std::vector<uint8>> setLocalData;
	// The payload of each write dynamic data command, without its sequence number.
	std::vector<std::vector<uint8>> writtenChunks;

	// The bond the chip returns to read dynamic data, one entry per chunk.
	std::vector<std::vector<uint8>> dynamicChunks;

	// How many write dynamic data commands the chip takes before it answers complete.
	uint8 writeChunksBeforeComplete = 1;

	// The address in the order the chip sends it: least significant byte first.
	uint8 wireAddress[6] = { 0x66, 0x55, 0x44, 0x33, 0x22, 0x11 };

	// A silent chip reads its commands and answers none of them.
	bool silent = false;

	FakePin requestPin;
	FakePin readyPin;
	FakePin resetPin;


private:
	std::vector<std::vector<uint8>> events;
	std::vector<uint8> captured;
	std::size_t exchangeIndex = 0;
	bool eventDelivered = false;
	bool requestLow = false;
	bool resetLow = false;
	bool setupMode = true;
	bool linked = false;
	uint16 setupCrc = 0xFFFF;
	uint8 openBitmap[8] = {};
	uint8 dynamicReadIndex = 0;


public:
	FakeNrf8001()
		: requestPin(*this, FakePin::Role::Request),
		readyPin(*this, FakePin::Role::Ready),
		resetPin(*this, FakePin::Role::Reset) { }


	// SPI: the bytes of the exchange, in order. Each byte the host sends is recorded, and the reply byte is the chip's.
	ResultStatus WriteReadBytes(uint8 *tx, uint8 *rx, uint32 size) override {
		for (uint32 index = 0; index < size; index++) {
			std::size_t position = exchangeIndex;
			exchangeIndex++;
			if (captured.size() <= position) {
				captured.resize(position + 1, 0);
			}
			captured[position] = tx[index];
			rx[index] = ReplyByte(position);
		}
		return ResultStatus::ok;
	}


	// Pushes an event: the body is the opcode and the parameters, and the length byte is put in front of it.
	void Push(const std::vector<uint8> &body) {
		std::vector<uint8> frame;
		frame.push_back(static_cast<uint8>(body.size()));
		frame.insert(frame.end(), body.begin(), body.end());
		events.push_back(frame);
	}


	void Connect(const uint8 *peerWire) {
		linked = true;
		std::vector<uint8> body = { 0x85, 0x00 };
		body.insert(body.end(), peerWire, peerWire + 6);
		Push(body);
	}


	void Disconnect() {
		linked = false;
		for (uint8 index = 0; index < 8; index++) {
			openBitmap[index] = 0;
		}
		Push({ 0x86, 0x00, 0x00 });
	}


	void SetPipeOpen(uint8 pipe, bool open) {
		if (open) {
			openBitmap[pipe >> 3] = static_cast<uint8>(openBitmap[pipe >> 3] | (1U << (pipe & 7)));
		} else {
			openBitmap[pipe >> 3] = static_cast<uint8>(openBitmap[pipe >> 3] & ~(1U << (pipe & 7)));
		}

		std::vector<uint8> body = { 0x88 };
		body.insert(body.end(), openBitmap, openBitmap + 8);
		for (uint8 index = 0; index < 8; index++) {
			body.push_back(0);
		}
		Push(body);
	}


	void GiveCredit(uint8 credit) {
		Push({ 0x8A, credit });
	}


	void ReceiveWrite(uint8 pipe, const std::vector<uint8> &data) {
		std::vector<uint8> body = { 0x8C, pipe };
		body.insert(body.end(), data.begin(), data.end());
		Push(body);
	}


	// A send on the pipe that the chip could not complete, with its error code (aci_evts.h:98, aci_protocol_defines.h:165 to :166).
	void PipeError(uint8 pipe, uint8 errorCode) {
		Push({ 0x8D, pipe, errorCode });
	}


	void ReportBond(uint8 statusCode) {
		Push({ 0x87, statusCode });
	}


	void EndAdvertising(uint8 commandOpcode) {
		Push({ 0x84, commandOpcode, statusAdvertisingTimeout });
	}


	bool IsLinked() const {
		return linked;
	}


	bool IsSetupMode() const {
		return setupMode;
	}


	// Pin levels, as the adapter sees them. Ready is high (not ready) unless REQN is low or an event waits.
	bool ReadyHigh() const {
		return events.empty() && !requestLow;
	}


	void PinSet(FakePin::Role role) {
		if (role == FakePin::Role::Request) {
			if (requestLow) {
				requestLow = false;
				EndTransaction();
			}
		} else if (role == FakePin::Role::Reset) {
			if (resetLow) {
				resetLow = false;
				Boot();
			}
		}
	}


	// REQN is the only line the chip answers with RDYN: when it goes low while RDYN is high, RDYN falls and its edge is raised.
	bool IsRequestLow() const {
		return requestLow;
	}


	void PinReset(FakePin::Role role) {
		if (role == FakePin::Role::Request) {
			bool readyWasHigh = ReadyHigh();
			requestLow = true;
			if (readyWasHigh) {
				readyPin.RaiseInterrupt();
			}
			captured.clear();
			exchangeIndex = 0;
			eventDelivered = false;
		} else if (role == FakePin::Role::Reset) {
			resetLow = true;
		}
	}


private:
	uint8 ReplyByte(std::size_t position) {
		if (position == 0) {
			return 0;
		}

		if (position == 1) {
			if (events.empty()) {
				return 0;
			}

			eventDelivered = true;
			return events.front()[0];
		}

		if (events.empty() || !eventDelivered) {
			return 0;
		}

		const std::vector<uint8> &frame = events.front();
		std::size_t frameIndex = position - 1;
		return frameIndex < frame.size() ? frame[frameIndex] : 0;
	}


	// The command ends with REQN going high: the captured bytes are the command, and the event the chip sent is taken off the queue.
	void EndTransaction() {
		if (!captured.empty() && captured[0] > 0 && captured.size() >= static_cast<std::size_t>(captured[0]) + 1) {
			std::vector<uint8> command(captured.begin(), captured.begin() + captured[0] + 1);
			commandFrames.push_back(command);
			if (!silent) {
				ProcessCommand(command);
			}
		}

		if (eventDelivered && !events.empty()) {
			events.erase(events.begin());
		}

		eventDelivered = false;
		captured.clear();
		exchangeIndex = 0;
	}


	// RESET going high: the chip starts again in setup mode, unlinked, with no pipe open.
	void Boot() {
		events.clear();
		setupMode = true;
		setupCrc = 0xFFFF;
		linked = false;
		for (uint8 index = 0; index < 8; index++) {
			openBitmap[index] = 0;
		}
		dynamicReadIndex = 0;
		setupMessages.clear();
		Push({ 0x81, 0x02, 0x00, totalCredit });
	}


	void ProcessCommand(const std::vector<uint8> &command) {
		uint8 opcode = command[1];
		switch (opcode) {
			case 0x06: {
				HandleSetup(command);
				break;
			}

			case 0x07: {
				HandleReadDynamic();
				break;
			}

			case 0x08: {
				HandleWriteDynamic(command);
				break;
			}

			case 0x0A: {
				std::vector<uint8> body = { 0x84, 0x0A, 0x00 };
				body.insert(body.end(), wireAddress, wireAddress + 6);
				body.push_back(0x00);
				Push(body);
				break;
			}

			case 0x0D: {
				std::vector<uint8> data(command.begin() + 2, command.end());
				setLocalData.push_back(data);
				Push({ 0x84, 0x0D, 0x00 });
				break;
			}

			case 0x0F:
			case 0x10:
			case 0x1C: {
				Push({ 0x84, opcode, 0x00 });
				break;
			}

			case 0x11: {
				Push({ 0x84, 0x11, 0x00 });
				Disconnect();
				break;
			}

			case 0x12: {
				Push({ 0x84, 0x12, 0x00 });
				break;
			}

			case 0x15: {
				std::vector<uint8> data(command.begin() + 2, command.end());
				sentPackets.push_back(data);
				Push({ 0x84, 0x15, 0x00 });
				break;
			}

			default: {
				break;
			}
		}
	}


	// Setup messages are accepted in setup mode only. Every block but the CRC is answered continue. The CRC block must match the
	// reference over the messages before it and the five bytes of its own header; a match completes the setup and restarts the chip
	// in standby.
	void HandleSetup(const std::vector<uint8> &command) {
		if (!setupMode) {
			return;
		}

		uint8 blockType = static_cast<uint8>(command[2] >> 4);
		if (blockType == 0x0F) {
			uint8 expected[2] = { command[5], command[6] };
			uint16 computed = ReferenceCrc16(setupCrc, command.data(), 5);
			if (expected[0] != static_cast<uint8>(computed >> 8) || expected[1] != static_cast<uint8>(computed & 0xFF)) {
				Push({ 0x84, 0x06, statusRefused });
				return;
			}

			setupMessages.push_back(command);
			Push({ 0x84, 0x06, statusComplete });
			setupMode = false;
			Push({ 0x81, 0x03, 0x00, totalCredit });
			return;
		}

		setupCrc = ReferenceCrc16(setupCrc, command.data(), static_cast<std::size_t>(command[0]) + 1);
		setupMessages.push_back(command);
		Push({ 0x84, 0x06, statusContinue });
	}


	void HandleReadDynamic() {
		uint8 sequence = static_cast<uint8>(dynamicReadIndex + 1);
		if (dynamicChunks.empty()) {
			dynamicReadIndex = 0;
			Push({ 0x84, 0x07, statusComplete, sequence });
			return;
		}

		const std::vector<uint8> &chunk = dynamicChunks[dynamicReadIndex];
		bool last = static_cast<std::size_t>(dynamicReadIndex) + 1 >= dynamicChunks.size();
		std::vector<uint8> body = { 0x84, 0x07, last ? statusComplete : statusContinue, sequence };
		body.insert(body.end(), chunk.begin(), chunk.end());
		Push(body);
		dynamicReadIndex = last ? 0 : static_cast<uint8>(dynamicReadIndex + 1);
	}


	void HandleWriteDynamic(const std::vector<uint8> &command) {
		std::vector<uint8> data(command.begin() + 3, command.end());
		writtenChunks.push_back(data);
		bool complete = writtenChunks.size() >= static_cast<std::size_t>(writeChunksBeforeComplete);
		Push({ 0x84, 0x08, complete ? statusComplete : statusContinue });
	}
};


inline FakePin::FakePin(FakeNrf8001 &chipRef, Role pinRole) : chip(chipRef), role(pinRole) { }


inline ResultStatus FakePin::SetParameters(Parameters parameters) {
	configured = parameters;
	return ResultStatus::ok;
}


inline void FakePin::RaiseInterrupt() {
	if (configured.mode == Mode::InterruptFalling && onInterrupt != nullptr) {
		onInterrupt(GetState());
	}
}


inline void FakePin::Set() {
	chip.PinSet(role);
}


inline void FakePin::Reset() {
	chip.PinReset(role);
}


inline bool FakePin::GetState() {
	if (role == Role::Ready) {
		return chip.ReadyHigh();
	}
	return true;
}
