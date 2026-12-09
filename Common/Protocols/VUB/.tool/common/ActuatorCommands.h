#pragma once
#include <Protocols/VUB/Files/FileCommands.h>
#include <Protocols/VUB/Requests.h>
#include <Utilities/DataTypes.h>


// The command set of the requests demo: a simulated actuator with a counter. The device (.demo/STM32G4/Application/DemoVub) and the PC
// check (vubcheck --requests) both compile this header, so the ids, the bodies and the reply layouts are described once.
//
// Each request body starts with a token the PC chooses, and each reply that carries the body echoes the token, so the PC can compare
// the bodies. The statuses of the interims and finals are one enum: step1 to step8 are the interims of a sweep, in order, done is the
// final of a sweep that ran to its end, and cancelled is the final of a sweep that its cancel stopped.


namespace Actuator {

enum class ActuatorStatus : uint8 {
	applied = 0,
	done = 1,
	step1 = 2,
	step2,
	step3,
	step4,
	step5,
	step6,
	step7,
	step8,
	cancelled = 10,
	// A transfer the device cannot start now: its slot still runs a transfer of the same command.
	busy = 11,
	// A transfer the device cannot start: the size is refused by its source or sink.
	refused = 12
};


// The largest number of steps of a sweep, and the largest time of a step in milliseconds.
constexpr uint8 MaxSweepSteps = 8;
constexpr uint16 MaxStepMs = 1000;

// The part size of a transfer, in bytes. Both ends set it, so each one's largest packet holds the other's PART: a PART is the part size,
// its 4-byte header and the index, which is 32 bytes at 24, the 32-byte payload of the stacks.
constexpr uint16 TransferPartBytes = 24;

// The part size of the vendor bulk chains with transfers (the F411 and P4 demos, and vubcheck --target f411 or p4). It is a multiple of
// 512, so an SD card reads whole sectors. The chain has no delivery layer: USB bulk is reliable, and the requests layer's transfers have
// their own credit, gap asks and CRC.
constexpr uint16 BulkTransferPartBytes = 2048;

// The payload of the bulk chains: the largest packet of their requests layer, which is a PART. A PART is its 4-byte header, the index of
// up to MaxPartWidth bytes, and the part, so the payload is 2056. The stack's MaxPayload and the links' bounds take it. The static_asserts
// tie it to the layer's own largest packet, so a change of the part size cannot leave the payload short of a PART.
constexpr uint16 BulkPayloadBytes = static_cast<uint16>(VUB::RequestWire::PartHeader + VUB::RequestWire::MaxPartWidth + BulkTransferPartBytes);
static_assert(BulkTransferPartBytes % 512 == 0, "the bulk part is a multiple of 512, so an SD card reads whole sectors");
// The largest packet of a layer with one transfer and the demos' three ASK ranges is the PART, which the payload holds exactly.
static_assert(BulkPayloadBytes == VUB::TransferPacketBytes(1, BulkTransferPartBytes, 3),
	"the bulk payload is the largest packet of the requests layer: a PART of the bulk part size");

// The length prefix of a bulk frame (the framing LengthPrefix<2> of the bulk chains): two bytes ahead of each payload.
constexpr uint16 BulkLengthPrefixBytes = 2;
// The receive ring of the bulk chains, in bytes (ReceiveRing() of the chain): two whole frames, each the payload and its length prefix.
// A Process takes at most the ring's free bytes from the link, so the ring bounds how many bytes arrive per Process. The default
// ring of 256 bytes would take 256 bytes per Process, far below what the bulk link can carry.
constexpr uint16 BulkReceiveRingBytes = 2 * (BulkPayloadBytes + BulkLengthPrefixBytes);

// The transfer window of the bulk chains, in parts: 32 parts of 2 KB, so 64 KB in flight. The receiver asks again when half the window is
// held, so a sink that writes 128 KB/s still asks every 256 ms, well inside the sender's deadline. The default window of 256 parts would wait
// for 256 KB, two seconds at that rate, and the sender's deadline ends the upload first.
constexpr uint32 BulkTransferWindow = 32;


struct SetBody {
	uint32 token = 0;
	uint16 level = 0;
	uint8 mode = 0;
};


struct SetReport {
	uint32 token = 0;
	uint16 level = 0;
	uint32 sets = 0;
};


struct SweepBody {
	uint32 token = 0;
	uint8 steps = 0;
	uint16 stepMs = 0;
};


struct SweepReport {
	uint32 token = 0;
	uint8 steps = 0;
	uint32 sweeps = 0;
};


struct TokenBody {
	uint32 token = 0;
};


// The body of a transfer request: the size of the data in bytes. A download's device serves that many bytes of the pattern; an upload's
// PC sends its pattern, and the device checks the size the transfer declares against its own bounds.
struct SizeBody {
	uint32 bytes = 0;
};


// The body of the plain events: a running number. The device's tick counts up, and the PC's note carries the number of its own.
struct NumberBody {
	uint32 number = 0;
};


// The counters of the device: how many of each command ran, how many cancel handlers ran and how many notes arrived. A hang counts the
// requests its handler took, not the time-outs. cancels and notes are 16-bit, so the reply fits the layer's payload; a run reads their
// difference, which holds while a run has fewer than 65536 of them.
struct Counters {
	uint32 sets = 0;
	uint32 sweeps = 0;
	uint32 kicks = 0;
	uint32 nudges = 0;
	uint32 hangs = 0;
	uint16 cancels = 0;
	uint16 notes = 0;
};

}


namespace VUB {

template<>
struct BodyOf<Actuator::SetBody> {
	static consteval auto Layout() {
		return Fields<Actuator::SetBody>()
			.Field<&Actuator::SetBody::token>()
			.Field<&Actuator::SetBody::level>()
			.Field<&Actuator::SetBody::mode>();
	}
};


template<>
struct BodyOf<Actuator::SetReport> {
	static consteval auto Layout() {
		return Fields<Actuator::SetReport>()
			.Field<&Actuator::SetReport::token>()
			.Field<&Actuator::SetReport::level>()
			.Field<&Actuator::SetReport::sets>();
	}
};


template<>
struct BodyOf<Actuator::SweepBody> {
	static consteval auto Layout() {
		return Fields<Actuator::SweepBody>()
			.Field<&Actuator::SweepBody::token>()
			.Field<&Actuator::SweepBody::steps>()
			.Field<&Actuator::SweepBody::stepMs>();
	}
};


template<>
struct BodyOf<Actuator::SweepReport> {
	static consteval auto Layout() {
		return Fields<Actuator::SweepReport>()
			.Field<&Actuator::SweepReport::token>()
			.Field<&Actuator::SweepReport::steps>()
			.Field<&Actuator::SweepReport::sweeps>();
	}
};


template<>
struct BodyOf<Actuator::TokenBody> {
	static consteval auto Layout() {
		return Fields<Actuator::TokenBody>()
			.Field<&Actuator::TokenBody::token>();
	}
};


template<>
struct BodyOf<Actuator::SizeBody> {
	static consteval auto Layout() {
		return Fields<Actuator::SizeBody>()
			.Field<&Actuator::SizeBody::bytes>();
	}
};


template<>
struct BodyOf<Actuator::NumberBody> {
	static consteval auto Layout() {
		return Fields<Actuator::NumberBody>()
			.Field<&Actuator::NumberBody::number>();
	}
};


template<>
struct BodyOf<Actuator::Counters> {
	static consteval auto Layout() {
		return Fields<Actuator::Counters>()
			.Field<&Actuator::Counters::sets>()
			.Field<&Actuator::Counters::sweeps>()
			.Field<&Actuator::Counters::kicks>()
			.Field<&Actuator::Counters::nudges>()
			.Field<&Actuator::Counters::hangs>()
			.Field<&Actuator::Counters::cancels>()
			.Field<&Actuator::Counters::notes>();
	}
};

}


namespace Actuator {

// The ids of the commands: the value is the id on the wire, so it never changes.
enum class ActuatorCommand : uint8 {
	set = 0x12,
	sweep = 0x13,
	kick = 0x14,
	nudge = 0x15,
	hang = 0x16,
	counters = 0x17,
	download = 0x18,
	upload = 0x19,
	// The file commands: the listing of a directory and the bytes of a file, by the path in the request (VUB::FileService).
	list = 0x1A,
	get = 0x1B,
	absent = 0x7F
};


// The ids of the events. sweepDone and tick come from the device, note from the PC; the device has the note's handler and the PC the other two.
enum class ActuatorEvent : uint8 {
	sweepDone = 0x40,
	tick = 0x41,
	note = 0x42
};


// The commands without their events. absent has no handler on the device, so the device refuses it as not supported; the PC uses it for that
// refusal. WithFiles adds the file commands after absent. A file command's request is a path of FilePathBytes, so the largest packet of the
// requests layer grows with it: a Reliable chain has a 32-byte payload and cannot carry the path. The Reliable chains (the G431 demo, and the
// uart and cdc links) therefore use the set without the file commands, and the bulk chains, which have no Reliable, use the set with them.
//
// The reply deadlines leave room for the loss check: with Retries(3) and TimeoutMs(200) a request can arrive 600 ms late, and its final can
// wait as long for a free place in the device's window.
//
// The commands are built by named functions, not lambdas: a field of a type built on a lambda has internal linkage, and the ticket fields of
// the device's sweep jobs would warn about it.
template<bool WithFiles>
constexpr auto ActuatorCommandsOf() {
	auto commands = VUB::Commands()
		.Command<ActuatorCommand::set>()
			.Request<SetBody>()
			.Reply<ActuatorStatus, SetReport>()
			.ReplyTimeoutMs(3000)
			.TicketTimeoutMs(1000)
		.Command<ActuatorCommand::sweep>()
			.Request<SweepBody>()
			.Reply<ActuatorStatus, SweepReport>()
			.Interim()
			.Cancellable()
			.ReplyTimeoutMs(12000)
			.TicketTimeoutMs(2000)
		.Command<ActuatorCommand::kick>()
			.Request<TokenBody>()
			.NoReply()
		.Command<ActuatorCommand::nudge>()
			.Request<TokenBody>()
			.Fire()
		.Command<ActuatorCommand::hang>()
			.Request<TokenBody>()
			.Reply<ActuatorStatus>()
			.ReplyTimeoutMs(2000)
			.TicketTimeoutMs(300)
		.Command<ActuatorCommand::counters>()
			.Reply<ActuatorStatus, Counters>()
			.ReplyTimeoutMs(3000)
			.TicketTimeoutMs(1000)
		.Command<ActuatorCommand::download>()
			.Request<SizeBody>()
			.Reply<ActuatorStatus>()
			.Download()
			.ReplyTimeoutMs(1000)
			.TicketTimeoutMs(10000)
		.Command<ActuatorCommand::upload>()
			.Request<SizeBody>()
			.Reply<ActuatorStatus>()
			.Upload()
			.ReplyTimeoutMs(1000)
			.TicketTimeoutMs(10000)
		.Command<ActuatorCommand::absent>()
			.Reply<ActuatorStatus>()
			.ReplyTimeoutMs(3000);
	if constexpr (WithFiles) {
		return commands
			.Command<ActuatorCommand::list>()
				.Request<VUB::FilePathBody>()
				.Reply<VUB::FileStatus>()
				.Download()
				.ReplyTimeoutMs(1000)
				.TicketTimeoutMs(10000)
			.Command<ActuatorCommand::get>()
				.Request<VUB::FilePathBody>()
				.Reply<VUB::FileStatus>()
				.Download()
				.ReplyTimeoutMs(1000)
				.TicketTimeoutMs(10000);
	} else {
		return commands;
	}
}


// The commands and the events of the set with the file commands or without them.
template<bool WithFiles>
constexpr auto DescribeActuatorOf() {
	return ActuatorCommandsOf<WithFiles>()
		.template Event<ActuatorEvent::sweepDone>()
			.template Body<SweepReport>()
			.Delivered()
		.template Event<ActuatorEvent::tick>()
			.template Body<NumberBody>()
		.template Event<ActuatorEvent::note>()
			.template Body<NumberBody>();
}


// The set without the file commands: the G431 demo, the uart and cdc links, and the F411 demo, which serve no file.
constexpr auto DescribeActuator() {
	return DescribeActuatorOf<false>();
}


// The set with the file commands: the bulk chains of the P4 demo and of vubcheck.
constexpr auto DescribeActuatorFiles() {
	return DescribeActuatorOf<true>();
}


using ActuatorCommands = VUB::CommandSet<&DescribeActuator>;
using ActuatorFileCommands = VUB::CommandSet<&DescribeActuatorFiles>;

}
