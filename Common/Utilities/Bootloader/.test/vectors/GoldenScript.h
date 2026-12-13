#pragma once
#include "../VubSimulator.h"
#include <Protocols/VUB/Framing/Cobs.h>
#include <Protocols/VUB/Layer/Reliable.h>
#include <Protocols/VUB/Requests.h>
#include <Protocols/VUB/Stack.h>
#include <Protocols/VUB/TestKit/Loopback.h>
#include <Protocols/VUB/Transform/Crc.h>
#include <Utilities/Bootloader/Vub/Commands.h>
#include <Utilities/Checksum/CRC/Preset/Crc16Modbus.h>
#include <array>
#include <cstddef>
#include <cstdio>
#include <span>
#include <string>
#include <vector>


// The golden vectors of the bootloader's VUB chain: the frames that the C++ requester and the device stack put on the line for one fixed
// script, each with the fields a decoder must find. The script runs the C++ requester against the simulator's device stack over an
// in-process line, with the host's start number 0x1234 and the device's 0. The clock is the rig's, so the frames are the same on every run.
//
// GoldenVectorsJson() is the file .tool/test/vectors/bootloader.json. It may run once per process: the simulator's core takes one loader.
namespace GoldenVectors {


using namespace VubBootloader;


constexpr std::size_t PayloadBytes = 96;
constexpr uint16 HostStart = 0x1234;

// The flash of the script: the region of the bootloader tests, whose header is its last 8 bytes.
constexpr uint32 GoldenFlashBase = 0x08000000UL;
constexpr uint32 GoldenFlashSize = 0x4000UL;
constexpr uint32 GoldenHeaderBytes = 8;


using VubStreamEnd = VUB::StreamEnd<128, 512>;
using VubLine = VUB::StreamLine<128, 512>;
using DeviceStack = VubSimulatorDevice::Stack<VubStreamEnd>;


inline uint32 requesterNowUs = 0;
inline uint32 clockMs = 0;


inline uint32 RequesterClockUs() {
	return requesterNowUs;
}


inline void RequesterReceive(const VUB::Meta&, std::span<const uint8>) {
}


// The C++ host: the requests of all commands and the built-in ping, four slots, and the chain of the size programs. The chain is built
// in a class template, so that its lambda has external linkage in this header.
// The chain as a named function template: a lambda in a header gives the stack a type with internal linkage (GCC's subobject-linkage).
template<typename LinkT>
constexpr auto RequesterChain() {
	return VUB::Builder()
		.SendQueue(4)
		.template Layer<VUB::Requests<BootloaderCommandsOf<AllOptions>, VUB::Handlers<>>>().Open(4).Ping(16).Transfers(1).PartBytes(TransferPartBytes)
		.template Layer<VUB::ReliableOf<PayloadBytes, 4>>().Sessionless().Retries(3).TimeoutMs(200).Window(4)
		.template Transform<VUB::Crc<Checksum::Crc16Modbus>>()
		.template Framing<VUB::Cobs>()
		.template Link<LinkT>()
		.MaxPayload(PayloadBytes)
		.ReceiveRing(1024)
		.template OnReceive<&RequesterReceive>()
		.template Clock<&RequesterClockUs>();
}


template<typename LinkT>
struct RequesterStackOf {
	using Type = VUB::Stack<&RequesterChain<LinkT>>;
};


using RequesterStack = typename RequesterStackOf<VubStreamEnd>::Type;


// One frame as it crossed the line: the direction and the bytes, COBS-encoded and with the zero delimiter.
struct Record {
	bool toDevice = false;
	std::vector<uint8> frame;
};


inline std::vector<Record> records;


// Passes the bytes of one line end to its stack, and keeps each frame (up to its zero delimiter) in the records.
template<typename StackT>
class RecordingFeed {
public:
	RecordingFeed(StackT& target, bool deviceSide) :
		stack(target),
		toDevice(deviceSide)
	{
	}


	void Feed(uint8 byte) {
		frame.push_back(byte);

		if (byte == 0) {
			Record record;
			record.toDevice = toDevice;
			record.frame = frame;
			records.push_back(record);
			frame.clear();
		}

		stack.Feed(byte);
	}


private:
	StackT& stack;
	bool toDevice = false;
	std::vector<uint8> frame;
};


// The answers of the requests, by slot. A slot is one request in flight.
struct Answer {
	bool done = false;
	ResultStatus result = ResultStatus::notAvailable;
	BootloaderStatus status = BootloaderStatus::InvalidCommand;
	std::vector<uint8> data;
	uint32 interims = 0;
};


inline std::array<Answer, 4> answers{};
inline bool pingDone = false;
inline ResultStatus pingResult = ResultStatus::notAvailable;


template<std::size_t Slot>
void RecordStatus(const VUB::Final<BootloaderStatus, VUB::NoBody>& final) {
	answers[Slot].done = true;
	answers[Slot].result = final.result;
	answers[Slot].status = final.status;
}


template<std::size_t Slot>
void RecordInfo(const VUB::Final<BootloaderStatus, InfoReply>& final) {
	answers[Slot].done = true;
	answers[Slot].result = final.result;
	answers[Slot].status = final.status;
}


template<std::size_t Slot>
void RecordInterim(const VUB::Progress<BootloaderStatus>& progress) {
	(void)progress;
	answers[Slot].interims++;
}


void OnGoldenPing(ResultStatus result, uint32 roundTripUs) {
	(void)roundTripUs;
	pingDone = true;
	pingResult = result;
}


// The image of an upload, read by the requester's transfer.
class ImageSource : public VUB::ISource {
public:
	explicit ImageSource(const std::vector<uint8>& data, uint32 declaredSize) :
		bytes(data),
		declared(declaredSize)
	{
	}


	uint32 Size() const override {
		return declared;
	}


	uint32 Tag() const override {
		return 0;
	}


	ResultStatus Read(uint32 offset, std::span<uint8> out) override {
		if (offset > bytes.size() || out.size() > bytes.size() - offset) {
			return ResultStatus::outOfRange;
		}

		for (std::size_t index = 0; index < out.size(); index++) {
			out[index] = bytes[offset + index];
		}

		return ResultStatus::ok;
	}


private:
	const std::vector<uint8>& bytes;
	uint32 declared = 0;
};


// Keeps the bytes of a read in the answer of its slot.
class ReadSink : public VUB::ISink {
public:
	explicit ReadSink(std::size_t slot) :
		answerSlot(slot)
	{
	}


	ResultStatus Write(uint32 offset, std::span<const uint8> bytes) override {
		(void)offset;
		answers[answerSlot].data.insert(answers[answerSlot].data.end(), bytes.begin(), bytes.end());
		return ResultStatus::ok;
	}


	void Finish(ResultStatus result, uint32 size, Result<uint32> crc) override {
		(void)result;
		(void)size;
		(void)crc;
	}


private:
	std::size_t answerSlot = 0;
};


// The rig: the device stack on one end of the line and the requester on the other. Nothing is dropped. The rig is a template, so that
// the stack types, whose lambdas are defined in this header, are not the fields of a class with external linkage (GCC's
// subobject-linkage warning).
template<typename Unused = void>
class GoldenRigOf {
public:
	GoldenRigOf() :
		device(line.a),
		requester(line.b),
		toDevice(device, true),
		toRequester(requester, false)
	{
		requester.template Find<VUB::ReliableOf<PayloadBytes, 4>>().SetStart(HostStart);
		for (uint32 round = 0; round < 50; round++) {
			Step(10);
		}
	}


	~GoldenRigOf() {
		VubSimulatorDevice::SimulatorDevice::ResetState();
	}


	void Step(uint32 deltaMs) {
		clockMs += deltaMs;
		requesterNowUs = clockMs * 1000;
		VubSimulatorDevice::simulatorNowUs = clockMs * 1000;
		VhalSim::SetMs(clockMs);
		line.SetNow(clockMs * 1000);
		line.DeliverToA(toDevice);
		device.Process();
		VubSimulatorDevice::SimulatorDevice::Process(clockMs);
		line.DeliverToB(toRequester);
		requester.Process();
	}


	VubLine line{VUB::Faults{}};
	DeviceStack device;
	RequesterStack requester;
	RecordingFeed<DeviceStack> toDevice;
	RecordingFeed<RequesterStack> toRequester;
};


using GoldenRig = GoldenRigOf<>;


template<std::size_t Slot>
bool Await(GoldenRig& rig, uint32 maxMs, uint32 stepMs) {
	for (uint32 elapsed = 0; elapsed < maxMs; elapsed += stepMs) {
		rig.Step(stepMs);
		if (answers[Slot].done) {
			return true;
		}
	}

	return answers[Slot].done;
}


template<std::size_t Slot>
void ClearAnswer() {
	answers[Slot] = Answer{};
}


// CRC-32 (IEEE 802.3, reflected), the CRC that Finalize checks.
inline uint32 Crc32Of(const std::vector<uint8>& bytes) {
	uint32 crc = 0xFFFFFFFFu;

	for (uint8 byte : bytes) {
		crc ^= byte;

		for (int bit = 0; bit < 8; bit++) {
			if ((crc & 1u) != 0) {
				crc = (crc >> 1) ^ 0xEDB88320u;
			} else {
				crc = crc >> 1;
			}
		}
	}

	return crc ^ 0xFFFFFFFFu;
}


// The fixed script. Each step is recorded in order; the return value is false when a step did not complete as the script expects.
inline bool RunScript(GoldenRig& rig, const std::vector<uint8>& image, const std::vector<uint8>& oversized) {
	bool ok = true;

	// ping: the requester's built-in request, answered by the device's AnswerPing
	pingDone = false;
	ResultStatus pingSent = rig.requester.Requests().Ping<&OnGoldenPing>(8);
	ok = ok && pingSent == ResultStatus::ok;
	for (uint32 steps = 0; steps < 300 && !pingDone; steps++) {
		rig.Step(20);
	}
	ok = ok && pingDone && pingResult == ResultStatus::ok;

	// GetInfo
	ClearAnswer<0>();
	ok = ok && rig.requester.Requests().template Send<BootloaderCommand::getInfo, &RecordInfo<0>>(VUB::NoBody{}).IsOk();
	ok = ok && Await<0>(rig, 3000, 20) && answers[0].status == BootloaderStatus::Success;

	// Erase, with its interims
	ClearAnswer<0>();
	ok = ok && rig.requester.Requests().template Send<BootloaderCommand::erase, &RecordStatus<0>, &RecordInterim<0>>(VUB::NoBody{}).IsOk();
	ok = ok && Await<0>(rig, 60000, 500) && answers[0].status == BootloaderStatus::Success && answers[0].interims >= 1;

	// A short upload: 100 bytes, which the transfer sends in parts with ASKs
	std::vector<uint8> shortImage(image.begin(), image.begin() + 100);
	ImageSource source(shortImage, static_cast<uint32>(shortImage.size()));
	ClearAnswer<2>();
	ok = ok && rig.requester.Requests().template Send<BootloaderCommand::upload, &RecordStatus<2>>(VUB::NoBody{}, source).IsOk();
	ok = ok && Await<2>(rig, 60000, 20) && answers[2].status == BootloaderStatus::Success;

	// Finalize with the CRC-32 and the size of the image
	FinalizeRequest finalize{};
	finalize.crc32 = Crc32Of(shortImage);
	finalize.size = static_cast<uint32>(shortImage.size());
	ClearAnswer<3>();
	ok = ok && rig.requester.Requests().template Send<BootloaderCommand::finalize, &RecordStatus<3>>(finalize).IsOk();
	ok = ok && Await<3>(rig, 3000, 20) && answers[3].status == BootloaderStatus::Success;

	// A refusal: an upload that declares more bytes than the region holds, so the device answers invalidParameters
	ImageSource tooBig(oversized, static_cast<uint32>(oversized.size()));
	ClearAnswer<2>();
	ok = ok && rig.requester.Requests().template Send<BootloaderCommand::upload, &RecordStatus<2>>(VUB::NoBody{}, tooBig).IsOk();
	ok = ok && Await<2>(rig, 3000, 20) && answers[2].status == BootloaderStatus::InvalidParameters;

	// Read: the first 16 bytes of the image
	ReadRequest read{};
	read.offset = 0;
	read.size = 16;
	ReadSink sink(1);
	ClearAnswer<1>();
	ok = ok && rig.requester.Requests().template Send<BootloaderCommand::read, &RecordStatus<1>>(read, sink).IsOk();
	ok = ok && Await<1>(rig, 3000, 20) && answers[1].status == BootloaderStatus::Success;
	ok = ok && answers[1].data == std::vector<uint8>(image.begin(), image.begin() + 16);

	return ok;
}


// --- Decoding: the fields of a frame, as a decoder finds them ---


inline std::string HexOf(std::span<const uint8> bytes) {
	static const char digits[] = "0123456789abcdef";
	std::string text;

	for (uint8 byte : bytes) {
		text.push_back(digits[byte >> 4]);
		text.push_back(digits[byte & 0x0F]);
	}

	return text;
}


inline std::string HexByte(uint8 value) {
	return "0x" + HexOf(std::span<const uint8>(&value, 1));
}


// COBS decode of a frame without its zero delimiter. Returns false when a code byte runs past the end of the frame.
inline bool CobsDecode(std::span<const uint8> encoded, std::vector<uint8>& decoded) {
	std::size_t index = 0;

	while (index < encoded.size()) {
		uint8 code = encoded[index];
		index++;

		if (code == 0) {
			return false;
		}

		if (index + (code - 1) > encoded.size()) {
			return false;
		}

		for (uint8 count = 1; count < code; count++) {
			decoded.push_back(encoded[index]);
			index++;
		}

		if (code != 0xFF && index < encoded.size()) {
			decoded.push_back(0);
		}
	}

	return true;
}


// CRC-16 Modbus: reflected polynomial 0xA001, initial value 0xFFFF; the trailer is low byte first.
inline uint16 Crc16Modbus(std::span<const uint8> bytes) {
	uint16 crc = 0xFFFF;

	for (uint8 byte : bytes) {
		crc = static_cast<uint16>(crc ^ byte);

		for (int bit = 0; bit < 8; bit++) {
			if ((crc & 1) != 0) {
				crc = static_cast<uint16>((crc >> 1) ^ 0xA001);
			} else {
				crc = static_cast<uint16>(crc >> 1);
			}
		}
	}

	return crc;
}


inline uint32 Le16(std::span<const uint8> bytes, std::size_t at) {
	return static_cast<uint32>(bytes[at]) | (static_cast<uint32>(bytes[at + 1]) << 8);
}


inline std::string Field(const std::string& name, const std::string& value) {
	return "\"" + name + "\": " + value;
}


inline std::string Quoted(const std::string& text) {
	return "\"" + text + "\"";
}


inline std::string NumberText(uint32 value) {
	return std::to_string(value);
}


// The Requests packet of the payload after the Reliable header: its kind and the fields of that kind, as JSON.
inline std::string DecodeRequests(std::span<const uint8> packet) {
	if (packet.empty()) {
		return "null";
	}

	std::string kind = HexByte(packet[0]);

	if (packet[0] == 0x01 && packet.size() >= 5) {
		return "{" + Field("kind", Quoted("REQUEST")) + ", " + Field("id", Quoted(HexByte(packet[1]))) + ", "
			+ Field("number", NumberText(Le16(packet, 2))) + ", " + Field("tag", Quoted(HexByte(packet[4]))) + ", "
			+ Field("body", Quoted(HexOf(packet.subspan(5)))) + "}";
	}

	if (packet[0] == 0x02 && packet.size() >= 6) {
		return "{" + Field("kind", Quoted("INTERIM")) + ", " + Field("number", NumberText(Le16(packet, 1))) + ", "
			+ Field("tag", Quoted(HexByte(packet[3]))) + ", " + Field("index", Quoted(HexByte(packet[4]))) + ", "
			+ Field("status", Quoted(HexByte(packet[5]))) + "}";
	}

	if (packet[0] == 0x03 && packet.size() >= 5) {
		std::string text = "{" + Field("kind", Quoted("FINAL")) + ", " + Field("number", NumberText(Le16(packet, 1))) + ", "
			+ Field("tag", Quoted(HexByte(packet[3]))) + ", " + Field("code", Quoted(HexByte(packet[4])));

		if (packet[4] == 0 && packet.size() >= 6) {
			text += ", " + Field("status", Quoted(HexByte(packet[5]))) + ", " + Field("body", Quoted(HexOf(packet.subspan(6))));
		}

		return text + "}";
	}

	if (packet[0] == 0x05 && packet.size() >= 4) {
		return "{" + Field("kind", Quoted("CANCEL")) + ", " + Field("number", NumberText(Le16(packet, 1))) + ", "
			+ Field("tag", Quoted(HexByte(packet[3]))) + "}";
	}

	return "{" + Field("kind", Quoted("unknown")) + ", " + Field("first", Quoted(kind)) + "}";
}


// The Reliable header of a payload, and the Requests packet after it. Returns false for a flag set this chain does not send.
inline bool DecodePayload(std::span<const uint8> payload, std::string& reliableJson, std::string& requestsJson) {
	if (payload.empty()) {
		return false;
	}

	uint8 flags = payload[0];
	std::size_t at = 1;
	std::string fields = Field("flags", Quoted(HexByte(flags)));

	// The chain is sessionless (Reliable.h, the sessionless parse): no session tag, and no sync, resync or counter flags (0x04, 0x08, 0x18)
	if ((flags & 0x0C) != 0) {
		return false;
	}

	if ((flags & 0x01) != 0) {
		if (payload.size() < at + 3) {
			return false;
		}

		fields += ", " + Field("sequence", NumberText(Le16(payload, at)));
		fields += ", " + Field("delta", NumberText(payload[at + 2]));
		at += 3;
	}

	if ((flags & 0x02) != 0) {
		if (payload.size() < at + 2) {
			return false;
		}

		fields += ", " + Field("ack_number", NumberText(Le16(payload, at)));
		at += 2;
	}

	reliableJson = "{" + fields + "}";

	if ((flags & 0x10) != 0) {
		requestsJson = "null";
		return at == payload.size();
	}

	requestsJson = DecodeRequests(payload.subspan(at));
	return true;
}


// One record of the JSON: its index, its direction, the frame, and the decoded fields (or the reason the frame did not decode).
inline std::string RecordJson(std::size_t index, const Record& record) {
	std::string direction = record.toDevice ? "host-to-device" : "device-to-host";
	std::string text = "    {" + Field("index", NumberText(static_cast<uint32>(index))) + ", " + Field("direction", Quoted(direction)) + ", "
		+ Field("frame", Quoted(HexOf(record.frame)));

	if (record.frame.size() < 2 || record.frame.back() != 0) {
		return text + ", " + Field("error", Quoted("frame does not decode")) + "}";
	}

	std::vector<uint8> encoded(record.frame.begin(), record.frame.end() - 1);
	std::vector<uint8> decoded;

	if (!CobsDecode(encoded, decoded) || decoded.size() < 3) {
		return text + ", " + Field("error", Quoted("frame does not decode")) + "}";
	}

	std::span<const uint8> payload(decoded.data(), decoded.size() - 2);
	uint16 expectedCrc = Crc16Modbus(payload);
	uint16 wireCrc = static_cast<uint16>(decoded[decoded.size() - 2] | (decoded[decoded.size() - 1] << 8));
	text += ", " + Field("crc", Quoted(expectedCrc == wireCrc ? "ok" : "mismatch"));
	text += ", " + Field("payload", Quoted(HexOf(payload)));

	std::string reliableJson;
	std::string requestsJson;

	if (!DecodePayload(payload, reliableJson, requestsJson)) {
		return text + ", " + Field("error", Quoted("payload does not decode")) + "}";
	}

	return text + ", " + Field("reliable", reliableJson) + ", " + Field("requests", requestsJson) + "}";
}


// The whole vector file for a run of the fixed script.
inline std::string GoldenVectorsJson() {
	records.clear();
	answers = {};
	pingDone = false;

	std::vector<uint8> image(100);

	for (std::size_t index = 0; index < image.size(); index++) {
		image[index] = static_cast<uint8>(index * 7 + 3);
	}

	// The oversized upload declares the capacity of the region (its size less the header) plus one byte, so it is refused.
	std::vector<uint8> oversized(GoldenFlashSize - GoldenHeaderBytes + 1, 0x55);

	FakeFlash flash(GoldenFlashBase, GoldenFlashSize);
	VubSimulatorDevice::simulatorCore.EmplacePlain(flash, GoldenFlashBase, GoldenFlashSize, 4);

	bool scriptOk = false;
	{
		GoldenRig rig;
		scriptOk = RunScript(rig, image, oversized);
	}

	std::string text = "{\n";
	text += "  \"schema\": \"vub-golden-1\",\n";
	text += "  \"script\": \"ping, GetInfo, Erase with interims, a 100-byte upload, Finalize, an oversized upload refused, Read\",\n";
	text += "  \"scriptCompleted\": " + std::string(scriptOk ? "true" : "false") + ",\n";
	text += "  \"records\": [\n";

	for (std::size_t index = 0; index < records.size(); index++) {
		text += RecordJson(index, records[index]);
		text += index + 1 < records.size() ? ",\n" : "\n";
	}

	text += "  ]\n}\n";
	return text;
}


}
