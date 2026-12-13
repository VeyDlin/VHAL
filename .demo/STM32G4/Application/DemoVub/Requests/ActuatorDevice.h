#pragma once
#include <Protocols/Vub/.tool/common/ActuatorCommands.h>
#include <Protocols/Vub/.tool/common/TransferPattern.h>
#include <Protocols/Vub/Framing/Cobs.h>
#include <Protocols/Vub/Layer/Reliable.h>
#include <Protocols/Vub/Stack.h>
#include <Protocols/Vub/Transform/Crc.h>
#include <Utilities/Checksum/Crc/Preset/Crc16Modbus.h>
#include <Utilities/DataTypes.h>
#include <array>
#include <cstddef>
#include <span>


// The device side of the requests demo: a simulated actuator. Its handlers run from the stacks' Process; a sweep answers in steps over
// time, and Tick sends the steps and the finals from the main loop. The counters count what the handlers ran, so the PC can compare
// them with the replies it got.
//
// A sweep can be cancelled. Its cancel handler stops the sweep and finishes the ticket with the cancelled status. A finished sweep
// (done) is announced with a Delivered event, and a tick event with a running number goes out every TickMs while a requester is
// connected. The PC's note event is counted in the counters reply.
//
// ActuatorClockUs is the microsecond clock of the stacks. The board defines it in DemoVub.cpp and the host loopback test in its own file.
namespace DemoVub {


using SetTicket = Vub::Ticket<Actuator::ActuatorCommands, Actuator::ActuatorCommand::set>;
using SweepTicket = Vub::Ticket<Actuator::ActuatorCommands, Actuator::ActuatorCommand::sweep>;
using HangTicket = Vub::Ticket<Actuator::ActuatorCommands, Actuator::ActuatorCommand::hang>;
using CountersTicket = Vub::Ticket<Actuator::ActuatorCommands, Actuator::ActuatorCommand::counters>;
using DownloadTicket = Vub::Ticket<Actuator::ActuatorCommands, Actuator::ActuatorCommand::download>;
using UploadTicket = Vub::Ticket<Actuator::ActuatorCommands, Actuator::ActuatorCommand::upload>;

// The sweeps the device runs at once. Each stack has four tickets, so a sweep that holds one of them is one of eight.
constexpr std::size_t SweepSlots = 8;
// The index of each stack that serves the actuator. A sweep and a tick belong to the stack that carries them.
constexpr std::size_t UartStackIndex = 0;
constexpr std::size_t CdcStackIndex = 1;
constexpr std::size_t ServingStacks = 2;
// The time between two ticks, in milliseconds.
constexpr uint32 TickMs = 500;
// The ranges of an ASK of a transfer. Four ranges make an ASK of 34 bytes, which is over the 32-byte payload of the stacks; three make 28.
constexpr uint8 TransferAskRanges = 3;


// One sweep in progress: its ticket, the steps given so far, and the time of the next step or of the final. A finished sweep keeps its
// report until its Delivered event is sent (reportPending), so its slot is kept until then.
struct SweepJob {
	SweepTicket ticket;
	bool active = false;
	bool reportPending = false;
	uint8 stack = 0;
	uint8 steps = 0;
	uint8 given = 0;
	uint16 stepMs = 0;
	uint32 token = 0;
	uint32 dueMs = 0;
	Actuator::SweepReport report{};
};


// The running number of the ticks one stack sends, and the time the next one is due.
struct TickState {
	uint32 number = 0;
	uint32 dueMs = 0;
};


// The counters of the device, and the sweep state the status block shows. unclaimed counts the payloads the requests layer did not take.
struct ActuatorState {
	Actuator::Counters counters{};
	uint32 interims = 0;
	uint32 interimBusy = 0;
	uint32 sweepsExpired = 0;
	uint32 sweepsActive = 0;
	uint32 unclaimed = 0;
	uint32 eventBusy = 0;
	uint32 transferBusy = 0;
	uint32 transferRefused = 0;
	uint32 transferBytes = 0;
};


inline ActuatorState state;
inline std::array<SweepJob, SweepSlots> sweeps{};
inline std::array<TickState, ServingStacks> ticks{};


// The sink of an upload on the device: it checks each part against the pattern and keeps none of the bytes. A part past the declared size,
// or one that differs from the pattern, is refused, and the transfer ends with that error. The bytes it has checked are counted in the state.
class PatternSink : public Vub::ISink {
private:
	uint32 size = 0;


public:
	PatternSink() = default;


	explicit PatternSink(uint32 sizeBytes) :
		size(sizeBytes)
	{
	}


	ResultStatus Write(uint32 offset, std::span<const uint8> bytes) override {
		if (offset > size || bytes.size() > static_cast<std::size_t>(size - offset)) {
			return ResultStatus::outOfRange;
		}

		for (std::size_t index = 0; index < bytes.size(); index++) {
			if (bytes[index] != Actuator::PatternByte(offset + static_cast<uint32>(index))) {
				return ResultStatus::invalidData;
			}
		}

		state.transferBytes += static_cast<uint32>(bytes.size());
		return ResultStatus::ok;
	}


	// The PC gets the result in the final of the upload, so the sink has nothing to keep.
	void Finish(ResultStatus, uint32, Result<uint32>) override {
	}
};


// The transfers of a stack. A transfer holds its source or its sink until it ends, so each stack keeps one of each. A request that finds its
// slot still in use is refused with busy.
struct TransferSlot {
	DownloadTicket download;
	UploadTicket upload;
	Actuator::PatternSource source;
	PatternSink sink;
};


inline std::array<TransferSlot, ServingStacks> transfers{};


uint32 ActuatorClockUs();


// The status of step number step (1 to MaxSweepSteps) of a sweep.
inline Actuator::ActuatorStatus StepStatus(uint8 step) {
	return static_cast<Actuator::ActuatorStatus>(static_cast<uint8>(Actuator::ActuatorStatus::step1) + step - 1);
}


// A slot that is neither running nor waiting for its Delivered event.
inline SweepJob* FreeSweep() {
	for (SweepJob& job : sweeps) {
		if (!job.active && !job.reportPending) {
			return &job;
		}
	}

	return nullptr;
}


// The running sweep of a stack with the request number. A cancel names its sweep this way: the numbers are unique on one stack.
inline SweepJob* FindSweep(std::size_t stack, uint16 number) {
	for (SweepJob& job : sweeps) {
		if (job.active && job.stack == stack && job.ticket.RequestNumber().number == number) {
			return &job;
		}
	}

	return nullptr;
}


void OnSet(SetTicket ticket, const Actuator::SetBody& body) {
	state.counters.sets++;
	Actuator::SetReport report{};
	report.token = body.token;
	report.level = body.level;
	report.sets = state.counters.sets;
	static_cast<void>(ticket.Finish(Actuator::ActuatorStatus::applied, report));
}


// The sweep takes the ticket and gives its steps from Tick. A sweep with no free job is not taken: with eight jobs and eight tickets
// over the two stacks, that does not happen, and the ticket times out if it does.
template<std::size_t Stack>
void OnSweep(SweepTicket ticket, const Actuator::SweepBody& body) {
	SweepJob* job = FreeSweep();
	if (job == nullptr) {
		return;
	}

	job->ticket = ticket;
	job->active = true;
	job->stack = static_cast<uint8>(Stack);
	job->steps = body.steps < 1 ? 1 : (body.steps > Actuator::MaxSweepSteps ? Actuator::MaxSweepSteps : body.steps);
	job->stepMs = body.stepMs < 1 ? 1 : (body.stepMs > Actuator::MaxStepMs ? Actuator::MaxStepMs : body.stepMs);
	job->given = 0;
	job->token = body.token;
	job->dueMs = 0;
	state.sweepsActive++;
}


// The cancel handler: it runs once per ticket, and it stops the sweep and finishes the ticket with the cancelled status. A ticket with no
// sweep of this device (its sweep was not taken) is left open, and the layer answers it with operationCancelled.
template<std::size_t Stack>
void OnSweepCancel(SweepTicket ticket) {
	state.counters.cancels++;
	SweepJob* job = FindSweep(Stack, ticket.RequestNumber().number);
	if (job == nullptr) {
		return;
	}

	Actuator::SweepReport report{};
	report.token = job->token;
	report.steps = job->given;
	report.sweeps = state.counters.sweeps;
	static_cast<void>(ticket.Finish(Actuator::ActuatorStatus::cancelled, report));
	job->active = false;
	state.sweepsActive--;
}


void OnKick(const Actuator::TokenBody& body) {
	(void)body;
	state.counters.kicks++;
}


void OnNudge(const Actuator::TokenBody& body) {
	(void)body;
	state.counters.nudges++;
}


// The handler takes the request and never finishes it: the ticket's time-out answers the PC with timeout.
void OnHang(HangTicket ticket, const Actuator::TokenBody& body) {
	(void)ticket;
	(void)body;
	state.counters.hangs++;
}


void OnCounters(CountersTicket ticket) {
	static_cast<void>(ticket.Finish(Actuator::ActuatorStatus::applied, state.counters));
}


// The PC's note: counted, and its number is not used.
void OnNote(const Actuator::NumberBody& body) {
	(void)body;
	state.counters.notes++;
}


// A download of the request's size: the slot's source serves the pattern, and the ticket sends it. The final is the done status. A request
// whose slot still runs a download is refused with busy, and one the layer cannot send is refused with refused.
template<std::size_t Stack>
void OnDownload(DownloadTicket ticket, const Actuator::SizeBody& body) {
	TransferSlot& slot = transfers[Stack];
	if (slot.download.Open()) {
		state.transferBusy++;
		static_cast<void>(ticket.Finish(Actuator::ActuatorStatus::busy));
		return;
	}

	slot.source = Actuator::PatternSource(body.bytes);
	slot.download = ticket;
	if (slot.download.Send(slot.source, Actuator::ActuatorStatus::done) != ResultStatus::ok) {
		state.transferRefused++;
		static_cast<void>(ticket.Finish(Actuator::ActuatorStatus::refused));
	}
}


// An upload: the slot's sink takes the parts and checks them against the pattern, for the size the upload declares. The refusals are those
// of OnDownload.
template<std::size_t Stack>
void OnUpload(UploadTicket ticket, const Actuator::SizeBody& body) {
	(void)body;
	TransferSlot& slot = transfers[Stack];
	if (slot.upload.Open()) {
		state.transferBusy++;
		static_cast<void>(ticket.Finish(Actuator::ActuatorStatus::busy));
		return;
	}

	slot.sink = PatternSink(ticket.Declared().size);
	slot.upload = ticket;
	if (slot.upload.Receive(slot.sink, Actuator::ActuatorStatus::done) != ResultStatus::ok) {
		state.transferRefused++;
		static_cast<void>(ticket.Finish(Actuator::ActuatorStatus::refused));
	}
}


// Gives the steps and the finals that are due. Step k goes out at (k - 1) steps' time, and the final at the time of the last step. A step the
// ticket cannot take yet (an interim not sent) is given on a later call, so the time is kept. A final of a sweep that ran to its end waits
// for ServeEvents to send its Delivered event.
inline void Tick(uint32 nowMs) {
	for (SweepJob& job : sweeps) {
		if (!job.active) {
			continue;
		}

		if (!job.ticket.Open()) {
			job.active = false;
			state.sweepsActive--;
			state.sweepsExpired++;
			continue;
		}

		if (static_cast<int32>(nowMs - job.dueMs) < 0) {
			continue;
		}

		if (job.given < job.steps) {
			if (job.ticket.Interim(StepStatus(static_cast<uint8>(job.given + 1))) != ResultStatus::ok) {
				state.interimBusy++;
				continue;
			}

			job.given++;
			state.interims++;
			job.dueMs = nowMs + job.stepMs;
			continue;
		}

		Actuator::SweepReport report{};
		report.token = job.token;
		report.steps = job.steps;
		report.sweeps = state.counters.sweeps + 1;
		if (job.ticket.Finish(Actuator::ActuatorStatus::done, report) != ResultStatus::ok) {
			continue;
		}

		state.counters.sweeps++;
		job.report = report;
		job.reportPending = true;
		job.active = false;
		state.sweepsActive--;
	}
}


// True when the stack's requester is connected. A link that reports no state is always connected.
template<typename StackType>
bool Connected(const StackType& stack) {
	if constexpr (requires { stack.LinkUp(); }) {
		return stack.LinkUp();
	} else {
		return true;
	}
}


// Sends the events of one stack: the Delivered events of its finished sweeps, then the tick when it is due and the requester is connected.
// A refused send is kept for the next call, so an event is not lost and a number is not skipped.
template<std::size_t Stack, typename StackType>
inline void ServeEvents(StackType& stack, uint32 nowMs) {
	auto handle = stack.Requests();
	for (SweepJob& job : sweeps) {
		if (!job.reportPending || job.stack != Stack) {
			continue;
		}

		if (handle.template Emit<Actuator::ActuatorEvent::sweepDone>(job.report) != ResultStatus::ok) {
			state.eventBusy++;
			break;
		}

		job.reportPending = false;
	}

	TickState& tick = ticks[Stack];
	if (!Connected(stack) || static_cast<int32>(nowMs - tick.dueMs) < 0) {
		return;
	}

	Actuator::NumberBody body{};
	body.number = tick.number + 1;
	if (handle.template Emit<Actuator::ActuatorEvent::tick>(body) != ResultStatus::ok) {
		state.eventBusy++;
		return;
	}

	tick.number++;
	tick.dueMs = nowMs + TickMs;
}


// The receive handler of the stacks: the requests layer takes the packets of the command set, so this gets only the payloads it does not take.
void OnPayload(const Vub::Meta&, std::span<const uint8> payload) {
	(void)payload;
	state.unclaimed++;
}


// The handlers of one stack. The sweep handlers carry the stack's index, so a cancel finds the sweep of its own stack.
template<std::size_t Stack>
using DeviceHandlersOf = Vub::Handlers<
	Vub::On<Actuator::ActuatorCommand::set, &OnSet>,
	Vub::On<Actuator::ActuatorCommand::sweep, &OnSweep<Stack>>,
	Vub::OnCancel<Actuator::ActuatorCommand::sweep, &OnSweepCancel<Stack>>,
	Vub::On<Actuator::ActuatorCommand::kick, &OnKick>,
	Vub::On<Actuator::ActuatorCommand::nudge, &OnNudge>,
	Vub::On<Actuator::ActuatorCommand::hang, &OnHang>,
	Vub::On<Actuator::ActuatorCommand::counters, &OnCounters>,
	Vub::On<Actuator::ActuatorCommand::download, &OnDownload<Stack>>,
	Vub::On<Actuator::ActuatorCommand::upload, &OnUpload<Stack>>,
	Vub::OnEvent<Actuator::ActuatorEvent::note, &OnNote>>;


// The chain of the device's UART: the requests over Reliable, CRC-16/MODBUS, then COBS. Four tickets; the payload is 32 bytes, the
// largest packet of the command set. The layer answers the pings of the PC.
template<typename LinkType>
struct UartActuatorStack {
	using Type = Vub::Stack<+[]() {
		return Vub::Builder()
			.Layer<Vub::Requests<Actuator::ActuatorCommands, DeviceHandlersOf<UartStackIndex>>>().Tickets(4).AnswerPing(16).Transfers(1).TransferCrc().AskRanges(TransferAskRanges).PartBytes(Actuator::TransferPartBytes)
			.Layer<Vub::Reliable>().Retries(3).TimeoutMs(200).Window(4).PayloadBytes(32)
			.Transform<Vub::Crc<Checksum::Crc16Modbus>>()
			.Framing<Vub::Cobs>()
			.template Link<LinkType>()
			.MaxPayload(32)
			.CountDrops()
			.template OnReceive<&OnPayload>()
			.template Clock<&ActuatorClockUs>();
	}>;
};


// The chain of the device's CDC-ACM serial port: the requests over Reliable, then COBS. The layer answers the pings of the PC.
template<typename LinkType>
struct CdcActuatorStack {
	using Type = Vub::Stack<+[]() {
		return Vub::Builder()
			.Layer<Vub::Requests<Actuator::ActuatorCommands, DeviceHandlersOf<CdcStackIndex>>>().Tickets(4).AnswerPing(16).Transfers(1).TransferCrc().AskRanges(TransferAskRanges).PartBytes(Actuator::TransferPartBytes)
			.Layer<Vub::Reliable>().Retries(3).TimeoutMs(200).Window(4).PayloadBytes(32)
			.Framing<Vub::Cobs>()
			.template Link<LinkType>()
			.MaxPayload(32)
			.CountDrops()
			.template OnReceive<&OnPayload>()
			.template Clock<&ActuatorClockUs>();
	}>;
};

}
