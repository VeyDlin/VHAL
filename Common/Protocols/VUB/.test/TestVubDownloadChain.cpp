#include "SimCheck.h"
#include "Chains.h"
#include "ReliableChains.h"
#include <Protocols/VUB/Framing/Cobs.h>
#include <Protocols/VUB/Layer/Reliable.h>
#include <Protocols/VUB/Requests.h>
#include <Protocols/VUB/Requests/Transfer.h>
#include <Protocols/VUB/Requests/Wire.h>
#include <Protocols/VUB/Stack.h>
#include <Protocols/VUB/Transform/Crc.h>
#include <Utilities/Checksum/CRC/Preset/Crc16Modbus.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>


// A download over a whole chain: the device runs the requests layer over Reliable, a CRC and COBS on a stream line, and a plain Reliable chain
// receives on the other end. The receiver takes what the device sends as payloads, and checks the parts, the bytes and the size of each
// frame on the line against the link's MaxPacket of 64 bytes (the size ahead of framing).


enum class ChainCommand : uint8 {
	read = 0x21
};


enum class ChainStatus : uint8 {
	done = 0
};


struct ChainRead {
	uint8 which = 0;
};


namespace VUB {

template<>
struct BodyOf<ChainRead> {
	static consteval auto Layout() {
		return Fields<ChainRead>()
			.Field<&ChainRead::which>();
	}
};

}


using ChainCommands = VUB::CommandSet<+[]() {
	return VUB::Commands()
		.Command<ChainCommand::read>()
			.Request<ChainRead>()
			.Reply<ChainStatus>()
			.Download()
			.TicketTimeoutMs(10000);
}>;


using ChainTicket = VUB::Ticket<ChainCommands, ChainCommand::read>;


inline ChainTicket heldRead{};
inline std::size_t readCount = 0;


void OnChainRead(ChainTicket ticket, const ChainRead& body) {
	(void)body;
	heldRead = ticket;
	readCount++;
}


void OnChainReadCancel(ChainTicket ticket) {
	(void)ticket;
}


using ChainHandlers = VUB::Handlers<
	VUB::On<ChainCommand::read, &OnChainRead>,
	VUB::OnCancel<ChainCommand::read, &OnChainReadCancel>>;


// The byte at an offset of the generated data.
uint8 ChainByte(uint32 offset) {
	return static_cast<uint8>((offset * 131u + (offset >> 7)) & 0xFFu);
}


class ChainSource : public VUB::ISource {
public:
	ChainSource(uint32 sizeBytes, uint32 tagValue) : size(sizeBytes), tag(tagValue) {
	}


	uint32 Size() const override {
		return size;
	}


	uint32 Tag() const override {
		return tag;
	}


	ResultStatus Read(uint32 offset, std::span<uint8> bytes) override {
		if (offset > size || bytes.size() > static_cast<std::size_t>(size - offset)) {
			return ResultStatus::outOfRange;
		}

		for (std::size_t index = 0; index < bytes.size(); index++) {
			bytes[index] = ChainByte(offset + static_cast<uint32>(index));
		}

		return ResultStatus::ok;
	}


private:
	uint32 size = 0;
	uint32 tag = 0;
};


// The device: the requests layer with one ticket and one transfer, over Reliable (40 bytes of payload, 4 packets in flight), a CRC-16 and COBS.
using DeviceDefault = VUB::Stack<+[]() {
	return VUB::Builder()
		.SendQueue(4)
		.Layer<VUB::Requests<ChainCommands, ChainHandlers>>().Tickets(1).Transfers(1)
		.Layer<VUB::ReliableOf<40, 4>>().Retries(3).TimeoutMs(200).Window(4)
		.Transform<VUB::Crc<Checksum::Crc16Modbus>>()
		.Framing<VUB::Cobs>()
		.Link<StreamEnd>()
		.MaxPayload(40)
		.ReceiveRing(1024)
		.OnReceive<&TestReceive>()
		.Clock<&TestClock>();
}>;


// The same device with the largest part size the room allows: 40 bytes of Reliable's payload, less the PART header and the width.
using DeviceFixed = VUB::Stack<+[]() {
	return VUB::Builder()
		.SendQueue(4)
		.Layer<VUB::Requests<ChainCommands, ChainHandlers>>().Tickets(1).Transfers(1).PartBytes(32)
		.Layer<VUB::ReliableOf<40, 4>>().Retries(3).TimeoutMs(200).Window(4)
		.Transform<VUB::Crc<Checksum::Crc16Modbus>>()
		.Framing<VUB::Cobs>()
		.Link<StreamEnd>()
		.MaxPayload(40)
		.ReceiveRing(1024)
		.OnReceive<&TestReceive>()
		.Clock<&TestClock>();
}>;


// The device with a CRC transform between the requests layer and Reliable, whose PayloadCapacity of 24 is the binding limit: the link's MaxPacket
// of 64 would allow larger parts. The default part is cut to the room below the requests layer, which is 24 less the CRC growth. Two ask ranges
// keep an ASK within that room (the builder checks it: an ASK of four ranges is 34 bytes).
using DeviceUnderCrc = VUB::Stack<+[]() {
	return VUB::Builder()
		.CountDrops()
		.SendQueue(4)
		.Layer<VUB::Requests<ChainCommands, ChainHandlers>>().Tickets(1).Transfers(1).AskRanges(2)
		.Transform<VUB::Crc<Checksum::Crc16Modbus>>()
		.Layer<VUB::ReliableOf<24, 4>>().Retries(3).TimeoutMs(200).Window(4)
		.Framing<VUB::Cobs>()
		.Link<StreamEnd>()
		.MaxPayload(24)
		.ReceiveRing(1024)
		.OnReceive<&TestReceive>()
		.Clock<&TestClock>();
}>;


// The peer of DeviceUnderCrc: the same order of blocks, CRC above Reliable, so the wire bytes match the device's. A chain may start with a
// transform, so the packets the device sends come up through the CRC to TestReceive.
using ReceiverUnderCrc = VUB::Stack<+[]() {
	return VUB::Builder()
		.CountDrops()
		.SendQueue(4)
		.Transform<VUB::Crc<Checksum::Crc16Modbus>>()
		.Layer<VUB::ReliableOf<40, 4>>().Retries(3).TimeoutMs(200).Window(4)
		.Framing<VUB::Cobs>()
		.Link<StreamEnd>()
		.MaxPayload(40)
		.ReceiveRing(1024)
		.OnReceive<&TestReceive>()
		.Clock<&TestClock>();
}>;


// The receiver: a plain Reliable chain, so every payload the device sends comes up to TestReceive.
using Receiver = VUB::Stack<+[]() {
	return VUB::Builder()
		.CountDrops()
		.SendQueue(4)
		.Layer<VUB::ReliableOf<40, 4>>().Retries(3).TimeoutMs(200).Window(4)
		.Transform<VUB::Crc<Checksum::Crc16Modbus>>()
		.Framing<VUB::Cobs>()
		.Link<StreamEnd>()
		.MaxPayload(40)
		.ReceiveRing(1024)
		.OnReceive<&TestReceive>()
		.Clock<&TestClock>();
}>;


// Hands the bytes a line delivers to the device, and to the receiver with the frame check.
template<typename DeviceT>
struct DeviceSink {
	DeviceT* device;


	void Feed(uint8 byte) {
		device->Feed(byte);
	}
};


// The COBS frames of the device's bytes, measured ahead of framing: the largest of them, and whether one was too long to keep.
struct FrameCheck {
	std::array<uint8, 512> frame{};
	std::size_t length = 0;
	std::size_t largest = 0;
	bool overflow = false;


	void Feed(uint8 byte) {
		if (byte != 0) {
			if (length < frame.size()) {
				frame[length] = byte;
			} else {
				overflow = true;
			}

			length++;
			return;
		}

		Close();
	}


private:
	void Close() {
		std::size_t decoded = 0;
		std::size_t index = 0;
		const std::size_t end = length < frame.size() ? length : frame.size();
		while (index < end) {
			const std::size_t code = frame[index];
			if (code == 0) {
				break;
			}

			index += code;
			decoded += code - 1;
			if (code < 255 && index < end) {
				decoded++;
			}
		}

		if (decoded > largest) {
			largest = decoded;
		}

		length = 0;
	}
};


template<typename ReceiverT>
struct ReceiverSink {
	ReceiverT* receiver;
	FrameCheck* check;


	void Feed(uint8 byte) {
		check->Feed(byte);
		receiver->Feed(byte);
	}
};


// One step of time: the clock moves, the bytes due reach their stacks, and both run Process.
template<typename DeviceT, typename ReceiverT>
void Step(DeviceT& device, ReceiverT& receiver, StreamLine& line, uint32 nowUs, FrameCheck& check) {
	testNowUs = nowUs;
	line.SetNow(nowUs);
	DeviceSink<DeviceT> toDevice{&device};
	line.DeliverToA(toDevice);
	ReceiverSink<ReceiverT> toReceiver{&receiver, &check};
	line.DeliverToB(toReceiver);
	receiver.Process();
	device.Process();
}


// The index of the first payload of a kind, from the given index on, or the count when none is there.
std::size_t FindKind(uint8 kind, std::size_t from) {
	const std::size_t end = testReceivedCount < testReceived.size() ? testReceivedCount : testReceived.size();
	for (std::size_t index = from; index < end; index++) {
		if (testReceivedLength[index] > 0 && testReceived[index][0] == kind) {
			return index;
		}
	}

	return end;
}


// A READ request for the device: kind, command, number, tag, and the one-byte body.
std::array<uint8, 6> ChainReadRequest(uint16 number, uint8 tag, uint8 which) {
	return {
		VUB::RequestWire::KindRequest,
		static_cast<uint8>(ChainCommand::read),
		static_cast<uint8>(number & 0xFFu),
		static_cast<uint8>(number >> 8),
		tag,
		which
	};
}


// The number of payloads of a kind the receiver has taken.
std::size_t CountKind(uint8 kind) {
	const std::size_t end = testReceivedCount < testReceived.size() ? testReceivedCount : testReceived.size();
	std::size_t count = 0;
	for (std::size_t index = 0; index < end; index++) {
		if (testReceivedLength[index] > 0 && testReceived[index][0] == kind) {
			count++;
		}
	}

	return count;
}


// What a run of one download showed at the receiver.
struct Outcome {
	bool started = false;
	bool ended = false;
	bool allRight = false;
	uint32 partBytes = 0;
	uint8 width = 0;
	std::size_t parts = 0;
	std::size_t partsReceived = 0;
	std::size_t largestFrame = 0;
	std::size_t largestPayload = 0;
	bool overflow = false;
	uint32 deviceRefusals = 0;
};


// Runs one download of size bytes from the device: the request, the START, an ASK for every part, the PARTs and the END. The receiver checks
// each part's bytes; the frames are measured on the line.
template<typename DeviceT, typename DeviceLayer = ReliableLayer, typename ReceiverT = Receiver>
Outcome RunDownload(uint32 size) {
	Outcome outcome{};
	ResetTestState();
	readCount = 0;
	heldRead = ChainTicket{};
	StreamLine line(VUB::Faults{});
	DeviceT device(line.a);
	ReceiverT receiver(line.b);
	GiveSessionOf<DeviceLayer>(device);
	GiveSession(receiver);
	FrameCheck check{};
	uint32 now = 1000;
	for (std::size_t idle = 0; idle < 20; idle++) {
		now += 1000;
		Step(device, receiver, line, now, check);
	}

	// The device starts its sending session with one send, which is busy until the sync is acknowledged: until then the receiver drops its packets.
	std::array<uint8, 1> trigger = {0xEE};
	ResultStatus triggered = ResultStatus::busy;
	for (std::size_t round = 0; round < 300 && triggered != ResultStatus::ok; round++) {
		triggered = device.template LayerOutbox<0>().Send(std::span<const uint8>(trigger.data(), trigger.size()));
		now += 1000;
		Step(device, receiver, line, now, check);
	}

	ChainSource source(size, 0x5A);
	std::array<uint8, 6> request = ChainReadRequest(7, 3, 0);
	// The first sends wait for the session of the link: the request is sent once the layer below takes it.
	ResultStatus sent = ResultStatus::busy;
	for (std::size_t step = 0; step < 300 && sent != ResultStatus::ok; step++) {
		sent = receiver.Send(std::span<const uint8>(request.data(), request.size()));
		now += 1000;
		Step(device, receiver, line, now, check);
	}

	for (std::size_t step = 0; step < 300 && readCount == 0; step++) {
		now += 1000;
		Step(device, receiver, line, now, check);
	}

	if (readCount == 0) {
		return outcome;
	}

	outcome.started = heldRead.Send(source, ChainStatus::done) == ResultStatus::ok;
	std::size_t startAt = FindKind(VUB::RequestWire::KindStart, 0);
	for (std::size_t step = 0; step < 3000 && startAt >= testReceivedCount; step++) {
		now += 1000;
		Step(device, receiver, line, now, check);
		startAt = FindKind(VUB::RequestWire::KindStart, 0);
	}

	if (startAt >= testReceivedCount) {
		outcome.overflow = check.overflow;
		return outcome;
	}

	VUB::RequestWire::StartFields start{};
	std::span<const uint8> startPacket(testReceived[startAt].data(), testReceivedLength[startAt]);
	if (!VUB::RequestWire::DecodeStart(startPacket, start)) {
		return outcome;
	}

	outcome.partBytes = start.partBytes;
	outcome.width = start.width;
	outcome.parts = (static_cast<std::size_t>(start.size) + start.partBytes - 1) / start.partBytes;
	VUB::RequestWire::PartRange range{};
	range.first = 0;
	range.length = static_cast<uint16>(outcome.parts);
	VUB::RequestWire::AskFields fields{};
	fields.number = start.number;
	fields.tag = start.tag;
	fields.dataTag = start.dataTag;
	std::array<uint8, 64> ask{};
	const std::size_t askLength = VUB::RequestWire::EncodeAsk(fields, std::span<const VUB::RequestWire::PartRange>(&range, 1), start.width, std::span<uint8>(ask));
	ResultStatus askSent = ResultStatus::busy;
	for (std::size_t step = 0; step < 300 && askSent != ResultStatus::ok; step++) {
		askSent = receiver.Send(std::span<const uint8>(ask.data(), askLength));
		if (askSent != ResultStatus::ok) {
			now += 1000;
			Step(device, receiver, line, now, check);
		}
	}

	if (askSent != ResultStatus::ok) {
		return outcome;
	}

	// The parts come in the rounds after the ASK. When all of them are in, the receiver asks with the done flag, and the device ends the transfer.
	for (std::size_t step = 0; step < 3000 && CountKind(VUB::RequestWire::KindPart) < outcome.parts; step++) {
		now += 1000;
		Step(device, receiver, line, now, check);
	}

	VUB::RequestWire::AskFields done{};
	done.number = start.number;
	done.tag = start.tag;
	done.dataTag = start.dataTag;
	done.flags = VUB::RequestWire::AskDoneFlag;
	std::array<uint8, 64> doneAsk{};
	const std::size_t doneLength = VUB::RequestWire::EncodeAsk(done, std::span<const VUB::RequestWire::PartRange>(), start.width, std::span<uint8>(doneAsk));
	ResultStatus doneSent = ResultStatus::busy;
	for (std::size_t step = 0; step < 300 && doneSent != ResultStatus::ok; step++) {
		doneSent = receiver.Send(std::span<const uint8>(doneAsk.data(), doneLength));
		if (doneSent != ResultStatus::ok) {
			now += 1000;
			Step(device, receiver, line, now, check);
		}
	}

	if (doneSent != ResultStatus::ok) {
		return outcome;
	}

	// The transfer ends with the FINAL of its request.
	std::size_t endAt = FindKind(VUB::RequestWire::KindFinal, 0);
	for (std::size_t step = 0; step < 3000 && endAt >= testReceivedCount; step++) {
		now += 1000;
		Step(device, receiver, line, now, check);
		endAt = FindKind(VUB::RequestWire::KindFinal, 0);
	}

	outcome.ended = endAt < testReceivedCount;
	outcome.largestFrame = check.largest;
	outcome.overflow = check.overflow;

	// The receiver's copy of the data: every PART's bytes at its offset.
	std::array<uint8, 1024> got{};
	std::array<bool, 1024> seen{};
	const std::size_t end = testReceivedCount < testReceived.size() ? testReceivedCount : testReceived.size();
	for (std::size_t index = 0; index < end; index++) {
		if (testReceivedLength[index] > outcome.largestPayload) {
			outcome.largestPayload = testReceivedLength[index];
		}

		if (testReceivedLength[index] == 0 || testReceived[index][0] != VUB::RequestWire::KindPart) {
			continue;
		}

		VUB::RequestWire::PartFields part{};
		std::span<const uint8> bytes;
		std::span<const uint8> packet(testReceived[index].data(), testReceivedLength[index]);
		if (!VUB::RequestWire::DecodePart(packet, start.width, part, bytes)) {
			continue;
		}

		outcome.partsReceived++;
		const std::size_t offset = static_cast<std::size_t>(part.index) * start.partBytes;
		for (std::size_t byte = 0; byte < bytes.size(); byte++) {
			if (offset + byte < got.size()) {
				got[offset + byte] = bytes[byte];
				seen[offset + byte] = true;
			}
		}
	}

	if constexpr (requires { device.Drops(); }) {
		const VUB::DropCounters deviceDrops = device.Drops();
		outcome.deviceRefusals = static_cast<uint32>(deviceDrops.sendError) + static_cast<uint32>(deviceDrops.layerError)
			+ static_cast<uint32>(deviceDrops.transformError) + static_cast<uint32>(deviceDrops.framingError) + static_cast<uint32>(deviceDrops.tooLong);
	}

	SIM_EXPECT(receiver.Drops().layerError == 0);
	SIM_EXPECT(receiver.Drops().transformError == 0);
	SIM_EXPECT(receiver.Drops().framingError == 0);
	SIM_EXPECT(receiver.Drops().ringFull == 0);
	SIM_EXPECT(receiver.Drops().queueFull == 0);
	SIM_EXPECT(receiver.Drops().tooLong == 0);
	outcome.allRight = size <= got.size();
	for (std::size_t pos = 0; pos < size && outcome.allRight; pos++) {
		outcome.allRight = seen[pos] && got[pos] == ChainByte(static_cast<uint32>(pos));
	}

	return outcome;
}


// The default part is the room below the requests layer, minus the PART header and the width: 40 - 8 = 32 bytes. The download of 1000 bytes
// is 32 parts, and the last one is short. Every byte arrives, and no frame on the line is larger than the link's MaxPacket.
void TestDefaultPartFillsTheRoomBelow() {
	Outcome outcome = RunDownload<DeviceDefault>(1000);
	SIM_EXPECT(outcome.started);
	SIM_EXPECT(outcome.partBytes == 32);
	SIM_EXPECT(outcome.parts == 32);
	SIM_EXPECT(outcome.partsReceived == 32);
	SIM_EXPECT(outcome.ended);
	SIM_EXPECT(outcome.allRight);
	SIM_EXPECT(!outcome.overflow);
	SIM_EXPECT(outcome.largestPayload <= 40);
	SIM_EXPECT(outcome.largestFrame <= 64);
}


// The same chain with PartBytes at the largest allowed size, 32, gives the same transfer.
void TestFixedPartAtTheLimit() {
	Outcome outcome = RunDownload<DeviceFixed>(1000);
	SIM_EXPECT(outcome.started);
	SIM_EXPECT(outcome.partBytes == 32);
	SIM_EXPECT(outcome.ended);
	SIM_EXPECT(outcome.allRight);
	SIM_EXPECT(outcome.largestPayload <= 40);
	SIM_EXPECT(outcome.largestFrame <= 64);
}


// A CRC transform sits between the requests layer and Reliable, and Reliable's PayloadCapacity of 24 is the binding limit. The default part is
// cut to the room that the CRC and Reliable leave, so every part fits Reliable: every byte arrives, the frames fit the link, and Reliable
// refuses nothing on the device.
void TestDefaultPartUnderCrcFitsReliable() {
	Outcome outcome = RunDownload<DeviceUnderCrc, VUB::ReliableOf<24, 4>, ReceiverUnderCrc>(1000);
	SIM_EXPECT(outcome.started);
	SIM_EXPECT(outcome.ended);
	SIM_EXPECT(outcome.partsReceived == outcome.parts);
	SIM_EXPECT(outcome.allRight);
	SIM_EXPECT(outcome.deviceRefusals == 0);
	SIM_EXPECT(outcome.largestPayload <= 24);
	SIM_EXPECT(!outcome.overflow);
	SIM_EXPECT(outcome.largestFrame <= 64);
}


int main() {
	TestDefaultPartFillsTheRoomBelow();
	TestFixedPartAtTheLimit();
	TestDefaultPartUnderCrcFitsReliable();
	return SimFinish("TestVubDownloadChain");
}
