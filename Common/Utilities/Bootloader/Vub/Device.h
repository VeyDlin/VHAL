#pragma once
#include <Protocols/VUB/Requests.h>
#include <Protocols/VUB/Requests/Transfer.h>
#include <Utilities/Bootloader/ImageCore.h>
#include <Utilities/Bootloader/Vub/Commands.h>
#include <Utilities/Bootloader/Vub/ImageSink.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <tuple>
#include <type_traits>


// The device side of the bootloader's commands: the handlers of VUB Requests over one core. The core keeps the image work, and each
// handler runs one of its gates and then its operation, in the order the packet protocol ran them.
//
// Binding: the device is a template on its core object, a reference with static storage (template<typename Core, Core& core>). The handlers
// are plain functions that reach the core through that reference, so the handler table is a constant, and no pointer is stored and no
// runtime binding is made. A board has one loader object, so it has one device; a test with another loader has another device type. The
// device keeps its tickets and its sink in static members, so one device runs one erase, one upload and one read at a time.
//
// Options: the optional commands (Read, UnlockDevice, UserData) are in the device only when their option is on (see Commands.h). An off
// command has no handler in the table, so its handler, its body code and its download path are not instantiated. The static members of an
// off command hold no ticket, and the handler functions of an off command are never named.
//
// Process(nowMs) is called by the application's loop. It steps the erase, sends its interims and runs the scheduled Start and Reset. The
// packet protocol held a scheduled Start or Reset back while a reply waited to be sent; a VUB reply leaves from the stack, which the device
// cannot see, so the 150 ms that the core waits before a scheduled Start or Reset is the time the reply has to leave.
namespace VubBootloader {


// The source of a read: the bytes of the image from base for size bytes, read through the core's read path. The read is checked at the
// source, so the image is not changed by a read, and the tag is 0 for every read.
template<typename Core>
class FlashSource : public VUB::ISource {
public:
	explicit FlashSource(Core& coreRef) :
		core(coreRef)
	{
	}


	// Sets the image bytes this read serves: base is the first offset, and sizeBytes the count, within the written image.
	void Begin(uint32 base, uint32 sizeBytes) {
		start = base;
		size = sizeBytes;
	}


	uint32 Size() const override {
		return size;
	}


	uint32 Tag() const override {
		return 0;
	}


	ResultStatus Read(uint32 offset, std::span<uint8> bytes) override {
		if (offset > size || bytes.size() > static_cast<std::size_t>(size - offset)) {
			return ResultStatus::outOfRange;
		}

		typename Core::ReadResult result = core.ReadUnchecked(start + offset, bytes);
		if (result.status != Core::BootloaderStatus::Success || result.bytesRead != bytes.size()) {
			return ResultStatus::error;
		}

		return ResultStatus::ok;
	}


private:
	Core& core;
	uint32 start = 0;
	uint32 size = 0;
};


// The state of an optional command that is off: the device holds no ticket or source for it.
struct NoOptionalState {
};


template<typename Core, Core& core, BootloaderOptions options = DefaultOptions, uint32 interimMs = EraseInterimMs>
class Device {
public:
	using BootloaderStatus = typename Core::BootloaderStatus;
	using CommandSet = BootloaderCommandsOf<options>;
	using EraseTicket = VUB::Ticket<CommandSet, BootloaderCommand::erase>;
	using UploadTicket = VUB::Ticket<CommandSet, BootloaderCommand::upload>;
	using ReadTicket = VUB::Ticket<CommandSet, BootloaderCommand::read>;
	using InfoTicket = VUB::Ticket<CommandSet, BootloaderCommand::getInfo>;
	using VerifyTicket = VUB::Ticket<CommandSet, BootloaderCommand::verify>;
	using FinalizeTicket = VUB::Ticket<CommandSet, BootloaderCommand::finalize>;
	using InitializationVectorTicket = VUB::Ticket<CommandSet, BootloaderCommand::setInitializationVector>;
	using StartTicket = VUB::Ticket<CommandSet, BootloaderCommand::start>;
	using ResetTicket = VUB::Ticket<CommandSet, BootloaderCommand::reset>;
	using StatusTicket = VUB::Ticket<CommandSet, BootloaderCommand::getStatus>;
	using UnlockTicket = VUB::Ticket<CommandSet, BootloaderCommand::unlockDevice>;
	using UserDataTicket = VUB::Ticket<CommandSet, BootloaderCommand::userData>;


	static_assert(std::is_same_v<BootloaderStatus, VubBootloader::BootloaderStatus>,
		"the core's BootloaderStatus is not the default accumulator's: the command set answers that enum, so the core must use the default size");


private:
	using ReadTicketState = std::conditional_t<options.read, ReadTicket, NoOptionalState>;

	static inline EraseTicket eraseTicket{};
	static inline UploadTicket uploadTicket{};
	static inline ReadTicketState readTicket{};
	static inline FlashSource<Core> flashSource{core};
	static inline ImageSink<Core> imageSink{core};
	static inline bool interimDue = false;
	static inline uint32 nextInterimMs = 0;


public:
	// Drops the tickets and the interim timing. A stack that holds a ticket of this device must not be destroyed before this call.
	static void ResetState() {
		eraseTicket = EraseTicket{};
		uploadTicket = UploadTicket{};
		if constexpr (options.read) {
			readTicket = ReadTicket{};
		}

		interimDue = false;
		nextInterimMs = 0;
	}


	// Steps the erase, sends the erase's interim when it is due, and runs the scheduled Start and Reset. nowMs is the application's clock.
	static void Process(uint32 nowMs) {
		std::optional<BootloaderStatus> erased = core.EraseStep();
		if (erased.has_value()) {
			static_cast<void>(eraseTicket.Finish(*erased));
		} else if (core.IsBusy() && eraseTicket.Open() && (interimDue || static_cast<int32>(nowMs - nextInterimMs) >= 0)) {
			if (eraseTicket.Interim(BootloaderStatus::Busy) == ResultStatus::ok) {
				interimDue = false;
				nextInterimMs = nowMs + interimMs;
			}
		}

		core.RunScheduled();
	}


	// GetInfo: the fields of the core's ImageInfo, and the optional commands of the options.
	static void OnGetInfo(InfoTicket ticket) {
		typename Core::ImageInfo info = core.Info();

		InfoReply reply{};
		reply.bootloaderVersion = info.bootloaderVersion;
		reply.memoryStart = info.memoryStart;
		reply.memorySize = info.memorySize;
		reply.protectionLevel = info.protectionLevel;
		reply.accessDenied = info.accessDenied;
		reply.cipher = info.cipher;
		reply.commands = OptionalCommandsOf(options);
		static_cast<void>(ticket.Finish(BootloaderStatus::Success, reply));
	}


	// Erase: the ticket is held for the whole erase. Process sends the interims and the final. Busy while an upload is open, since the
	// erase would change the flash under the parts that come next.
	static void OnErase(EraseTicket ticket) {
		if (uploadTicket.Open()) {
			static_cast<void>(ticket.Finish(BootloaderStatus::Busy));
			return;
		}

		BootloaderStatus status = core.BeginErase();
		if (status != BootloaderStatus::Success) {
			static_cast<void>(ticket.Finish(status));
			return;
		}

		eraseTicket = ticket;
		interimDue = true;
	}


	// Upload: the sink takes the parts of the upload. The refusals, in order: the write gate (Busy during an erase, the access level, the
	// read-out protection, an empty upload), a second upload while one runs, a size past the region without its header, a write stream that
	// is not at its start, and a part size that is not a whole number of AES blocks.
	static void OnUpload(UploadTicket ticket) {
		VUB::DeclaredUpload declared = ticket.Declared();

		BootloaderStatus gate = core.WriteGate(declared.size);
		if (gate != BootloaderStatus::Success) {
			static_cast<void>(ticket.Finish(gate));
			return;
		}

		if (uploadTicket.Open()) {
			static_cast<void>(ticket.Finish(BootloaderStatus::Busy));
			return;
		}

		typename Core::ImageInfo info = core.Info();
		const uint32 headerBytes = sizeof(typename Core::FirmwareHeader);
		const uint32 capacity = info.memorySize > headerBytes ? info.memorySize - headerBytes : 0;
		if (declared.size > capacity) {
			static_cast<void>(ticket.Finish(BootloaderStatus::InvalidParameters));
			return;
		}

		if (core.Status().bytesReceived != 0) {
			static_cast<void>(ticket.Finish(BootloaderStatus::NotReady));
			return;
		}

		if (declared.partBytes == 0 || declared.partBytes % 16 != 0) {
			static_cast<void>(ticket.Finish(BootloaderStatus::InvalidParameters));
			return;
		}

		imageSink.Start(declared.size, capacity);
		uploadTicket = ticket;
		ResultStatus received = ticket.Receive(imageSink, BootloaderStatus::Success);
		if (received != ResultStatus::ok) {
			static_cast<void>(ticket.Finish(received == ResultStatus::busy ? BootloaderStatus::Busy : BootloaderStatus::Error));
			uploadTicket = UploadTicket{};
		}
	}


	// Read: a download of the image from the offset, for as many bytes as are written. Refused under AES or read-out protection (the read
	// gate), Busy while an erase runs, and EndOfData at or past the written bytes. Only in the device when the read option is on.
	static void OnRead(ReadTicket ticket, const ReadRequest& body) {
		BootloaderStatus gate = core.ReadGate();
		if (gate != BootloaderStatus::Success) {
			static_cast<void>(ticket.Finish(gate));
			return;
		}

		if (body.size == 0) {
			static_cast<void>(ticket.Finish(BootloaderStatus::InvalidParameters));
			return;
		}

		const uint32 written = core.WrittenBytes();
		if (body.offset >= written) {
			static_cast<void>(ticket.Finish(BootloaderStatus::EndOfData));
			return;
		}

		if (readTicket.Open()) {
			static_cast<void>(ticket.Finish(BootloaderStatus::Busy));
			return;
		}

		flashSource.Begin(body.offset, std::min(body.size, written - body.offset));
		readTicket = ticket;
		if (readTicket.Send(flashSource, BootloaderStatus::Success) != ResultStatus::ok) {
			static_cast<void>(ticket.Finish(BootloaderStatus::Busy));
			readTicket = ReadTicket{};
		}
	}


	static void OnVerify(VerifyTicket ticket) {
		static_cast<void>(ticket.Finish(core.Verify()));
	}


	// Finalize: the host's CRC-32 and size against the core's. A transfer in progress is refused, so that the size is of the whole image.
	static void OnFinalize(FinalizeTicket ticket, const FinalizeRequest& body) {
		if (uploadTicket.Open()) {
			static_cast<void>(ticket.Finish(BootloaderStatus::Busy));
			return;
		}

		BootloaderStatus gate = core.FinalizeGate();
		if (gate != BootloaderStatus::Success) {
			static_cast<void>(ticket.Finish(gate));
			return;
		}

		typename Core::FirmwareHeader expected{};
		expected.crc32 = body.crc32;
		expected.size = body.size;
		static_cast<void>(ticket.Finish(core.FinalizeUnchecked(expected)));
	}


	// SetInitializationVector: Busy while an upload is open, since a new vector would change the chain under the parts that come next. The
	// core checks Busy, the access level and the mode, as it did for the packet protocol.
	static void OnSetInitializationVector(InitializationVectorTicket ticket, const InitializationVectorRequest& body) {
		if (uploadTicket.Open()) {
			static_cast<void>(ticket.Finish(BootloaderStatus::Busy));
			return;
		}

		static_cast<void>(ticket.Finish(core.SetInitializationVector(body.initializationVector)));
	}


	static void OnStart(StartTicket ticket) {
		BootloaderStatus status = core.Start();
		if (status != BootloaderStatus::Success) {
			static_cast<void>(ticket.Finish(status));
			return;
		}

		static_cast<void>(ticket.Finish(BootloaderStatus::Success));
		core.ScheduleStart();
	}


	static void OnReset(ResetTicket ticket) {
		if (core.IsBusy()) {
			static_cast<void>(ticket.Finish(BootloaderStatus::Busy));
			return;
		}

		static_cast<void>(ticket.Finish(BootloaderStatus::Success));
		core.ScheduleReset();
	}


	// GetStatus works during an erase, as it did.
	static void OnGetStatus(StatusTicket ticket) {
		typename Core::ImageStatus status = core.Status();

		StatusReply reply{};
		reply.state = static_cast<uint8>(status.state);
		reply.bytesReceived = status.bytesReceived;
		static_cast<void>(ticket.Finish(BootloaderStatus::Success, reply));
	}


	// UnlockDevice: Busy during an erase, and while an upload is open, since an unlock may mass-erase the flash under the parts. Only in the
	// device when the unlockDevice option is on.
	static void OnUnlockDevice(UnlockTicket ticket, const UnlockRequest& body) {
		if (core.IsBusy() || uploadTicket.Open()) {
			static_cast<void>(ticket.Finish(BootloaderStatus::Busy));
			return;
		}

		static_cast<void>(ticket.Finish(core.Unlock(std::span<const uint8>(body.password.data(), body.passwordSize))));
	}


	// UserData: the core's handler gets the operation, the type and the data, as one payload. The reply carries what the handler returned.
	// Only in the device when the userData option is on.
	static void OnUserData(UserDataTicket ticket, const UserDataRequest& body) {
		if (core.IsBusy()) {
			static_cast<void>(ticket.Finish(BootloaderStatus::Busy, UserDataReply{}));
			return;
		}

		std::array<uint8, 2 + TailMaxBytes> payload{};
		payload[0] = body.operation;
		payload[1] = body.dataType;
		std::copy_n(body.data.begin(), body.dataSize, payload.begin() + 2);

		typename Core::UserDataResult result = core.UserData(std::span<const uint8>(payload.data(), 2 + static_cast<std::size_t>(body.dataSize)));
		if (result.status != BootloaderStatus::Success) {
			static_cast<void>(ticket.Finish(result.status, UserDataReply{}));
			return;
		}

		if (result.data.size() > TailMaxBytes) {
			static_cast<void>(ticket.Finish(BootloaderStatus::Error, UserDataReply{}));
			return;
		}

		UserDataReply reply{};
		std::copy(result.data.begin(), result.data.end(), reply.data.begin());
		reply.dataSize = static_cast<uint8>(result.data.size());
		static_cast<void>(ticket.Finish(BootloaderStatus::Success, reply));
	}
};


// The handler entries of the required commands, of the device type DeviceT.
template<typename DeviceT>
constexpr auto RequiredEntries() {
	return std::tuple<
		VUB::On<BootloaderCommand::getInfo, &DeviceT::OnGetInfo>,
		VUB::On<BootloaderCommand::erase, &DeviceT::OnErase>,
		VUB::On<BootloaderCommand::upload, &DeviceT::OnUpload>,
		VUB::On<BootloaderCommand::verify, &DeviceT::OnVerify>,
		VUB::On<BootloaderCommand::finalize, &DeviceT::OnFinalize>,
		VUB::On<BootloaderCommand::setInitializationVector, &DeviceT::OnSetInitializationVector>,
		VUB::On<BootloaderCommand::start, &DeviceT::OnStart>,
		VUB::On<BootloaderCommand::reset, &DeviceT::OnReset>,
		VUB::On<BootloaderCommand::getStatus, &DeviceT::OnGetStatus>>{};
}


// The handler entry of Read: none when the read option is off, so OnRead is never named then.
template<typename DeviceT, BootloaderOptions options>
constexpr auto ReadEntries() {
	if constexpr (options.read) {
		return std::tuple<VUB::On<BootloaderCommand::read, &DeviceT::OnRead>>{};
	} else {
		return std::tuple<>{};
	}
}


template<typename DeviceT, BootloaderOptions options>
constexpr auto UnlockDeviceEntries() {
	if constexpr (options.unlockDevice) {
		return std::tuple<VUB::On<BootloaderCommand::unlockDevice, &DeviceT::OnUnlockDevice>>{};
	} else {
		return std::tuple<>{};
	}
}


template<typename DeviceT, BootloaderOptions options>
constexpr auto UserDataEntries() {
	if constexpr (options.userData) {
		return std::tuple<VUB::On<BootloaderCommand::userData, &DeviceT::OnUserData>>{};
	} else {
		return std::tuple<>{};
	}
}


// The handler list of a tuple of entries, as the Requests layer takes it.
template<typename EntryTuple>
struct HandlersOfEntries;


template<typename... Entry>
struct HandlersOfEntries<std::tuple<Entry...>> {
	using Type = VUB::Handlers<Entry...>;
};


// The handlers of the device with the options, for the Requests layer of its stack. The entries of the commands that are off are not in it.
template<typename Core, Core& core, BootloaderOptions options = DefaultOptions, uint32 interimMs = EraseInterimMs>
using DeviceHandlersOf = typename HandlersOfEntries<decltype(std::tuple_cat(
	RequiredEntries<Device<Core, core, options, interimMs>>(),
	ReadEntries<Device<Core, core, options, interimMs>, options>(),
	UnlockDeviceEntries<Device<Core, core, options, interimMs>, options>(),
	UserDataEntries<Device<Core, core, options, interimMs>, options>()))>::Type;


}
