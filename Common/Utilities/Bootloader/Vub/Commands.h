#pragma once
#include <Protocols/VUB/Requests.h>
#include <Utilities/Bootloader/ImageCore.h>
#include <Utilities/DataTypes.h>
#include <array>
#include <cstddef>


// The bootloader's commands on VUB Requests: the ids, the bodies and the replies of the device and of the host. The command ids are the
// codes of the packet protocol, so a command keeps its code. Every reply carries the core's BootloaderStatus (the wire values are kept).
// The request and reply bodies are little-endian, as the VUB bodies are.
namespace VubBootloader {


// The status of every reply. The core's enum is named here, so a command set and a device agree on it. The enum is the default
// accumulator's: a core with another accumulator size has its own enum type, and the device checks that it is this one.
using BootloaderStatus = ImageCore<>::BootloaderStatus;


// The largest tail of a body that carries bytes: the password of UnlockDevice and the data of UserData. It is the largest that fits the
// payload of the device's stack (see Device.h, which checks it against the stack's payload).
constexpr std::size_t TailMaxBytes = 48;

// The part size of an upload and of a read, in bytes. Both ends use it. It is a multiple of 16, the AES block, and so of every write
// alignment a loader takes (the FLASH loader accepts only powers of two up to 8): the checks are compile-time here and in the upload's
// declared part size, which the device refuses unless it is a multiple of 16.
constexpr uint16 TransferPartBytes = 48;
static_assert(TransferPartBytes % 16 == 0, "a transfer part is a whole number of AES blocks, so of every loader's write alignment");

// The interim period of an erase, in milliseconds: the device sends an interim this often while the erase runs. The deadlines of the erase
// are three periods, so that one interim lost in a retry chain (three retries of 200 ms each, see the stack) does not end the request.
constexpr uint32 EraseInterimMs = 1000;
constexpr uint32 EraseDeadlineMs = 3 * EraseInterimMs;


// The ids of the commands. The value is the id on the wire, so it never changes. Ping is the built-in ping of VUB, not a command here.
enum class BootloaderCommand : uint8 {
	getInfo = 0x02,
	erase = 0x10,
	upload = 0x11,
	read = 0x12,
	verify = 0x13,
	finalize = 0x14,
	setInitializationVector = 0x18,
	start = 0x20,
	reset = 0x21,
	getStatus = 0x30,
	unlockDevice = 0x40,
	userData = 0x50
};


// The reply of GetInfo: the fields of the core's ImageInfo. The packet limits of the old protocol are the transport's, so they are not here.
struct InfoReply {
	uint64 bootloaderVersion = 0;
	uint32 memoryStart = 0;
	uint32 memorySize = 0;
	uint8 protectionLevel = 255;
	uint8 accessDenied = 0;
	uint8 cipher = 0;
};


// The request of Read: the offset of the image and the number of bytes to read from it.
struct ReadRequest {
	uint32 offset = 0;
	uint32 size = 0;
};


// The request of Finalize: the CRC-32 and the size of the plaintext image, as the host computed them.
struct FinalizeRequest {
	uint32 crc32 = 0;
	uint32 size = 0;
};


// The request of SetInitializationVector: the vector of the next image.
struct InitializationVectorRequest {
	std::array<uint8, 16> initializationVector{};
};


// The reply of GetStatus: the state (0 idle, 2 processing), three reserved bytes that are always zero, and the bytes received.
struct StatusReply {
	uint8 state = 0;
	std::array<uint8, 3> reserved{};
	uint32 bytesReceived = 0;
};


// The request of UnlockDevice: the password, whose length is passwordSize. The core refuses a password under 16 bytes.
struct UnlockRequest {
	std::array<uint8, TailMaxBytes> password{};
	uint8 passwordSize = 0;
};


// The request of UserData: the operation (0 read, 1 write), the data type, and the data of a write.
struct UserDataRequest {
	uint8 operation = 0;
	uint8 dataType = 0;
	std::array<uint8, TailMaxBytes> data{};
	uint8 dataSize = 0;
};


// The reply of UserData: the data the handler returned. A write may return none.
struct UserDataReply {
	std::array<uint8, TailMaxBytes> data{};
	uint8 dataSize = 0;
};


}


namespace VUB {

template<>
struct BodyOf<VubBootloader::InfoReply> {
	static consteval auto Layout() {
		return Fields<VubBootloader::InfoReply>()
			.Field<&VubBootloader::InfoReply::bootloaderVersion>()
			.Field<&VubBootloader::InfoReply::memoryStart>()
			.Field<&VubBootloader::InfoReply::memorySize>()
			.Field<&VubBootloader::InfoReply::protectionLevel>()
			.Field<&VubBootloader::InfoReply::accessDenied>()
			.Field<&VubBootloader::InfoReply::cipher>();
	}
};


template<>
struct BodyOf<VubBootloader::ReadRequest> {
	static consteval auto Layout() {
		return Fields<VubBootloader::ReadRequest>()
			.Field<&VubBootloader::ReadRequest::offset>()
			.Field<&VubBootloader::ReadRequest::size>();
	}
};


template<>
struct BodyOf<VubBootloader::FinalizeRequest> {
	static consteval auto Layout() {
		return Fields<VubBootloader::FinalizeRequest>()
			.Field<&VubBootloader::FinalizeRequest::crc32>()
			.Field<&VubBootloader::FinalizeRequest::size>();
	}
};


template<>
struct BodyOf<VubBootloader::InitializationVectorRequest> {
	static consteval auto Layout() {
		return Fields<VubBootloader::InitializationVectorRequest>()
			.Field<&VubBootloader::InitializationVectorRequest::initializationVector>();
	}
};


template<>
struct BodyOf<VubBootloader::StatusReply> {
	static consteval auto Layout() {
		return Fields<VubBootloader::StatusReply>()
			.Field<&VubBootloader::StatusReply::state>()
			.Field<&VubBootloader::StatusReply::reserved>()
			.Field<&VubBootloader::StatusReply::bytesReceived>();
	}
};


template<>
struct BodyOf<VubBootloader::UnlockRequest> {
	static consteval auto Layout() {
		return Fields<VubBootloader::UnlockRequest>()
			.Tail<&VubBootloader::UnlockRequest::password, &VubBootloader::UnlockRequest::passwordSize>();
	}
};


template<>
struct BodyOf<VubBootloader::UserDataRequest> {
	static consteval auto Layout() {
		return Fields<VubBootloader::UserDataRequest>()
			.Field<&VubBootloader::UserDataRequest::operation>()
			.Field<&VubBootloader::UserDataRequest::dataType>()
			.Tail<&VubBootloader::UserDataRequest::data, &VubBootloader::UserDataRequest::dataSize>();
	}
};


template<>
struct BodyOf<VubBootloader::UserDataReply> {
	static consteval auto Layout() {
		return Fields<VubBootloader::UserDataReply>()
			.Tail<&VubBootloader::UserDataReply::data, &VubBootloader::UserDataReply::dataSize>();
	}
};


}


namespace VubBootloader {


// The command description. The timeouts: a command with an interim has its deadlines (see EraseDeadlineMs); a command that runs a transfer
// keeps its ticket for the whole transfer; the others answer at once and take a second at most. UnlockDevice may mass-erase the flash when
// read-out protection is removed on STM32, so its deadlines are the long ones of the old tool's erase.
constexpr auto DescribeBootloader() {
	return VUB::Commands()
		.Command<BootloaderCommand::getInfo>()
			.Reply<BootloaderStatus, InfoReply>()
			.ReplyTimeoutMs(1000)
			.TicketTimeoutMs(1000)
		.Command<BootloaderCommand::erase>()
			.Reply<BootloaderStatus>()
			.Interim()
			.ReplyTimeoutMs(EraseDeadlineMs)
			.TicketTimeoutMs(EraseDeadlineMs)
		.Command<BootloaderCommand::upload>()
			.Reply<BootloaderStatus>()
			.Upload()
			.ReplyTimeoutMs(1000)
			.TicketTimeoutMs(60000)
		.Command<BootloaderCommand::read>()
			.Request<ReadRequest>()
			.Reply<BootloaderStatus>()
			.Download()
			.ReplyTimeoutMs(1000)
			.TicketTimeoutMs(60000)
		.Command<BootloaderCommand::verify>()
			.Reply<BootloaderStatus>()
			.ReplyTimeoutMs(3000)
			.TicketTimeoutMs(3000)
		.Command<BootloaderCommand::finalize>()
			.Request<FinalizeRequest>()
			.Reply<BootloaderStatus>()
			.ReplyTimeoutMs(3000)
			.TicketTimeoutMs(3000)
		.Command<BootloaderCommand::setInitializationVector>()
			.Request<InitializationVectorRequest>()
			.Reply<BootloaderStatus>()
			.ReplyTimeoutMs(1000)
			.TicketTimeoutMs(1000)
		.Command<BootloaderCommand::start>()
			.Reply<BootloaderStatus>()
			.ReplyTimeoutMs(1000)
			.TicketTimeoutMs(1000)
		.Command<BootloaderCommand::reset>()
			.Reply<BootloaderStatus>()
			.ReplyTimeoutMs(1000)
			.TicketTimeoutMs(1000)
		.Command<BootloaderCommand::getStatus>()
			.Reply<BootloaderStatus, StatusReply>()
			.ReplyTimeoutMs(1000)
			.TicketTimeoutMs(1000)
		.Command<BootloaderCommand::unlockDevice>()
			.Request<UnlockRequest>()
			.Reply<BootloaderStatus>()
			.ReplyTimeoutMs(60000)
			.TicketTimeoutMs(60000)
		.Command<BootloaderCommand::userData>()
			.Request<UserDataRequest>()
			.Reply<BootloaderStatus, UserDataReply>()
			.ReplyTimeoutMs(3000)
			.TicketTimeoutMs(3000);
}


using BootloaderCommands = VUB::CommandSet<&DescribeBootloader>;


}
