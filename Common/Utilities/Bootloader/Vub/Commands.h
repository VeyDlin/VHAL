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


// The options of a device and of its command set. An optional command that is off is not in the command set, so a request for it is refused
// by the layer as not supported, and its handler, its body code and its download path are not compiled into the image. The defaults are the
// tool's flash flow, which uses none of the three optional commands. tickets is the number of requests the device holds at once. An erase
// holds its ticket, so with one ticket a request during an erase is refused busy by the layer (see the wiki).
struct BootloaderOptions {
	bool read = false;
	bool unlockDevice = false;
	bool userData = false;
	uint8 tickets = 1;
};


// The defaults: the tool's flash flow, with the three optional commands off and one ticket.
inline constexpr BootloaderOptions DefaultOptions{};

// Every option on, with four tickets: the command set of the earlier measures, and the size of the probe that has all commands.
inline constexpr BootloaderOptions AllOptions{true, true, true, 4};


// The bits of InfoReply::commands: one bit for each optional command the device has. A host reads them with GetInfo, so it needs no probe.
namespace OptionalCommandBits {


inline constexpr uint8 read = 0x01;
inline constexpr uint8 unlockDevice = 0x02;
inline constexpr uint8 userData = 0x04;


}


// The value of InfoReply::commands for a device with these options.
constexpr uint8 OptionalCommandsOf(const BootloaderOptions& options) {
	uint8 bits = 0;
	if (options.read) {
		bits |= OptionalCommandBits::read;
	}

	if (options.unlockDevice) {
		bits |= OptionalCommandBits::unlockDevice;
	}

	if (options.userData) {
		bits |= OptionalCommandBits::userData;
	}

	return bits;
}


// The reply of GetInfo: the fields of the core's ImageInfo, and the optional commands of the device. The packet limits of the old protocol
// are the transport's, so they are not here.
struct InfoReply {
	uint64 bootloaderVersion = 0;
	uint32 memoryStart = 0;
	uint32 memorySize = 0;
	uint8 protectionLevel = 255;
	uint8 accessDenied = 0;
	uint8 cipher = 0;
	uint8 commands = 0;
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
			.Field<&VubBootloader::InfoReply::cipher>()
			.Field<&VubBootloader::InfoReply::commands>();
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


// The optional commands. Each one is appended to the chain only when its option is on, and returns the chain as an open command, so the
// commands that follow it are appended to it. A command that is off adds nothing.
template<BootloaderOptions options, typename ChainT>
constexpr auto WithRead(ChainT chain) {
	if constexpr (options.read) {
		return chain.template Command<BootloaderCommand::read>()
			.template Request<ReadRequest>()
			.template Reply<BootloaderStatus>()
			.Download()
			.ReplyTimeoutMs(1000)
			.TicketTimeoutMs(60000);
	} else {
		return chain;
	}
}


template<BootloaderOptions options, typename ChainT>
constexpr auto WithUnlockDevice(ChainT chain) {
	if constexpr (options.unlockDevice) {
		return chain.template Command<BootloaderCommand::unlockDevice>()
			.template Request<UnlockRequest>()
			.template Reply<BootloaderStatus>()
			.ReplyTimeoutMs(60000)
			.TicketTimeoutMs(60000);
	} else {
		return chain;
	}
}


template<BootloaderOptions options, typename ChainT>
constexpr auto WithUserData(ChainT chain) {
	if constexpr (options.userData) {
		return chain.template Command<BootloaderCommand::userData>()
			.template Request<UserDataRequest>()
			.template Reply<BootloaderStatus, UserDataReply>()
			.ReplyTimeoutMs(3000)
			.TicketTimeoutMs(3000);
	} else {
		return chain;
	}
}


// The command description for the options. The timeouts: a command with an interim has its deadlines (see EraseDeadlineMs); a command that runs
// a transfer keeps its ticket for the whole transfer; the others answer at once and take a second at most. UnlockDevice may mass-erase the flash
// when read-out protection is removed on STM32, so its deadlines are the long ones of the old tool's erase.
template<BootloaderOptions options>
constexpr auto DescribeBootloader() {
	return WithUserData<options>(WithUnlockDevice<options>(
		WithRead<options>(VUB::Commands()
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
				.TicketTimeoutMs(60000))
			.template Command<BootloaderCommand::verify>()
				.template Reply<BootloaderStatus>()
				.ReplyTimeoutMs(3000)
				.TicketTimeoutMs(3000)
			.template Command<BootloaderCommand::finalize>()
				.template Request<FinalizeRequest>()
				.template Reply<BootloaderStatus>()
				.ReplyTimeoutMs(3000)
				.TicketTimeoutMs(3000)
			.template Command<BootloaderCommand::setInitializationVector>()
				.template Request<InitializationVectorRequest>()
				.template Reply<BootloaderStatus>()
				.ReplyTimeoutMs(1000)
				.TicketTimeoutMs(1000)
			.template Command<BootloaderCommand::start>()
				.template Reply<BootloaderStatus>()
				.ReplyTimeoutMs(1000)
				.TicketTimeoutMs(1000)
			.template Command<BootloaderCommand::reset>()
				.template Reply<BootloaderStatus>()
				.ReplyTimeoutMs(1000)
				.TicketTimeoutMs(1000)
			.template Command<BootloaderCommand::getStatus>()
				.template Reply<BootloaderStatus, StatusReply>()
				.ReplyTimeoutMs(1000)
				.TicketTimeoutMs(1000)));
}


// The command set of the options: the required commands, and the optional ones that the options turn on.
template<BootloaderOptions options>
using BootloaderCommandsOf = VUB::CommandSet<&DescribeBootloader<options>>;


}
