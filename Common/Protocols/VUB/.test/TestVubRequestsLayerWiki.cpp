#include "SimCheck.h"
#include <Protocols/VUB/Framing/Cobs.h>
#include <Protocols/VUB/Layer/Reliable.h>
#include <Protocols/VUB/Requests.h>
#include <Protocols/VUB/Stack.h>
#include <Protocols/VUB/Transform/Crc.h>
#include <Utilities/Checksum/CRC/Preset/Crc16Modbus.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <cstddef>
#include <span>

// The first example of Layer/Requests.md, compiled as it is written there, with the main of this test added below it.

// --- snippet: Layer/Requests.md, the device ---
#include <Protocols/VUB/Framing/Cobs.h>
#include <Protocols/VUB/Layer/Reliable.h>
#include <Protocols/VUB/Requests.h>
#include <Protocols/VUB/Stack.h>
#include <Protocols/VUB/Transform/Crc.h>
#include <Utilities/Checksum/CRC/Preset/Crc16Modbus.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <span>


namespace Motor {

enum class MotorStatus : uint8 {
	started = 0,
	warming = 1
};


enum class MotorCommand : uint8 {
	start = 0x12,
	stop = 0x13
};


struct MotorStart {
	uint16 speedRpm = 0;
	uint8 direction = 0;
};


struct MotorReport {
	uint16 speedRpm = 0;
};

}


namespace VUB {

template<>
struct BodyOf<Motor::MotorStart> {
	static consteval auto Layout() {
		return Fields<Motor::MotorStart>()
			.Field<&Motor::MotorStart::speedRpm>()
			.Field<&Motor::MotorStart::direction>();
	}
};


template<>
struct BodyOf<Motor::MotorReport> {
	static consteval auto Layout() {
		return Fields<Motor::MotorReport>()
			.Field<&Motor::MotorReport::speedRpm>();
	}
};

}


namespace Motor {

using MotorCommands = VUB::CommandSet<+[]() {
	return VUB::Commands()
		.Command<MotorCommand::start>()
			.Request<MotorStart>()
			.Reply<MotorStatus, MotorReport>()
			.Interim()
			.ReplyTimeoutMs(5000)
			.TicketTimeoutMs(60000)
		.Command<MotorCommand::stop>()
			.Reply<MotorStatus>()
			.ReplyTimeoutMs(2000)
			.TicketTimeoutMs(2000);
}>;


using StartTicket = VUB::Ticket<MotorCommands, MotorCommand::start>;
using StopTicket = VUB::Ticket<MotorCommands, MotorCommand::stop>;


void OnStart(StartTicket ticket, const MotorStart& body) {
	(void)body;
	(void)ticket.Interim(MotorStatus::warming);
	MotorReport report{};
	(void)ticket.Finish(MotorStatus::started, report);
}


void OnStop(StopTicket ticket) {
	(void)ticket.Finish(MotorStatus::started);
}


using DeviceHandlers = VUB::Handlers<
	VUB::On<MotorCommand::start, &OnStart>,
	VUB::On<MotorCommand::stop, &OnStop>>;

}


// The link is a stub here: a board puts its UART in its place. Write takes the bytes and reports them sent.
struct UartLink {
	static constexpr VUB::LinkTraits traits = VUB::LinkTraits().MaxPacket(64).HalfDuplex().Starts(VUB::Initiator::Either);


	Result<std::size_t> Write(std::span<const uint8> bytes) {
		return bytes.size();
	}
};


void HandlePacket(const VUB::Meta&, std::span<const uint8>) {
}


uint32 MicrosecondClock() {
	return 0;
}


using DeviceLink = VUB::Stack<+[]() {
	return VUB::Builder()
		.Layer<VUB::Requests<Motor::MotorCommands, Motor::DeviceHandlers>>()
			.Tickets(4)
		.Layer<VUB::ReliableOf<40, 4>>()
			.Retries(3)
			.TimeoutMs(200)
			.Window(4)
		.Transform<VUB::Crc<Checksum::Crc16Modbus>>()
		.Framing<VUB::Cobs>()
		.Link<UartLink>()
		.MaxPayload(40)
		.OnReceive<&HandlePacket>()
		.Clock<&MicrosecondClock>();
}>;
// --- end snippet ---


// --- snippet: Layer/Requests.md, the requester ---
void OnStartFinal(const VUB::Final<Motor::MotorStatus, Motor::MotorReport>& reply) {
	(void)reply;
}


void OnStartInterim(const VUB::Progress<Motor::MotorStatus>& progress) {
	(void)progress;
}


void OnStopFinal(const VUB::Final<Motor::MotorStatus, VUB::NoBody>& reply) {
	(void)reply;
}


using RequesterLink = VUB::Stack<+[]() {
	return VUB::Builder()
		.Layer<VUB::Requests<Motor::MotorCommands, VUB::Handlers<>>>().Open(2)
		.Layer<VUB::ReliableOf<40, 4>>()
			.Retries(3)
			.TimeoutMs(200)
			.Window(4)
		.Transform<VUB::Crc<Checksum::Crc16Modbus>>()
		.Framing<VUB::Cobs>()
		.Link<UartLink>()
		.MaxPayload(40)
		.OnReceive<&HandlePacket>()
		.Clock<&MicrosecondClock>();
}>;


// A start request with an interim reply, and a stop request, which has no body and no interim replies.
inline void SendCommands(RequesterLink& link) {
	(void)link.Requests().Send<Motor::MotorCommand::start, &OnStartFinal, &OnStartInterim>(Motor::MotorStart{1200, 1});
	(void)link.Requests().Send<Motor::MotorCommand::stop, &OnStopFinal>();
}
// --- end snippet ---


// --- snippet: Layer/Requests.md, the upload ---
#include <Drivers/Memory/RandomAccess/IRandomAccessMemory.h>
#include <Protocols/VUB/Requests.h>
#include <Protocols/VUB/Requests/Transfer.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <span>


enum class BootStatus : uint8 {
	written = 0,
	badSize = 1
};


enum class BootCommand : uint8 {
	write = 0x30
};


struct ImageInfo {
	uint8 slot = 0;
};


namespace VUB {

template<>
struct BodyOf<ImageInfo> {
	static consteval auto Layout() {
		return Fields<ImageInfo>()
			.Field<&ImageInfo::slot>();
	}
};

}


using BootCommands = VUB::CommandSet<+[]() {
	return VUB::Commands()
		.Command<BootCommand::write>()
			.Request<ImageInfo>()
			.Reply<BootStatus>()
			.Upload()
			.ReplyTimeoutMs(1000)
			.TicketTimeoutMs(5000);
}>;


using WriteTicket = VUB::Ticket<BootCommands, BootCommand::write>;


// The flash of the image: a NOR driver in a product, a stub here.
constexpr uint32 imageCapacity = 0x30000U;


class ImageFlash : public IRandomAccessMemory {
public:
	uint32 GetCapacity() const override {
		return imageCapacity;
	}


	ResultStatus Read(uint32, std::span<uint8>) override {
		return ResultStatus::notSupported;
	}


	ResultStatus Write(uint32, std::span<const uint8>) override {
		return ResultStatus::notSupported;
	}
};


inline ImageFlash imageFlash{};
inline VUB::MemorySink imageSink(imageFlash, 0U, imageCapacity);


// The device's handler: it reads the declared size first, and refuses an upload its sink cannot hold before any part is sent.
void OnWrite(WriteTicket ticket, const ImageInfo& info) {
	const VUB::DeclaredUpload declared = ticket.Declared();
	if (info.slot != 0 || declared.size > imageCapacity) {
		(void)ticket.Finish(BootStatus::badSize);
		return;
	}

	(void)ticket.Receive(imageSink, BootStatus::written);
}


using BootHandlers = VUB::Handlers<VUB::On<BootCommand::write, &OnWrite>>;


// The PC's side: a source over the image, and the final handler of the request.
inline VUB::MemorySource imageSource(imageFlash, 0U, imageCapacity, 0x1234U);


void OnImageFinal(const VUB::Final<BootStatus, VUB::NoBody>& reply) {
	(void)reply;
}


template<typename Handle>
void SendImage(Handle& handle) {
	(void)handle.template Send<BootCommand::write, &OnImageFinal>(ImageInfo{0}, imageSource);
}
// --- end snippet ---


int main() {
	static_assert(sizeof(DeviceLink) > 0);
	static_assert(sizeof(RequesterLink) > 0);
	SIM_EXPECT(Motor::MotorCommands::commandCount == 2);
	SIM_EXPECT(Motor::MotorCommands::largestRequest == 3);
	return SimFinish("TestVubRequestsLayerWiki");
}
