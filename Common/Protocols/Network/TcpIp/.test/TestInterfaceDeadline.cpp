#include "SimulatedLink.h"
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Protocols/Network/TcpIp/TcpSocket.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <Utilities/Time/Ticks.h>
#include <VhalCheck.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdio>
#include <memory>
#include <span>
#include <vector>


// The deadline of a stack, MillisecondsToDeadline, must be exact. Two pairs of stacks run the same script with the same seeds. The first pair is
// polled every millisecond. The second is polled only when a frame waits on its link, after a call of the application, and when its deadline has
// come. The logs of the frames that each link sent, with the millisecond and the bytes, must be equal. The same runs count the polls, and check that
// a deadline is never 0 after a pass, and that an idle connection costs no poll. Each timer alone is checked at its own time, with the clock near the
// wrap as well.
namespace {


// The clock of the tests. The stacks read it, and only the test moves it.
uint32 deadlineNowMs = 0U;


uint32 DeadlineNowMs() {
	return deadlineNowMs;
}


uint32 DeadlineRandom() {
	return 0x11223344U;
}


constexpr MacAddress macOne{ { 0x02, 0x00, 0x00, 0x00, 0x00, 0x0A } };
constexpr MacAddress macTwo{ { 0x02, 0x00, 0x00, 0x00, 0x00, 0x0B } };
constexpr Ipv4Address addressOne(192, 168, 1, 10);
constexpr Ipv4Address addressTwo(192, 168, 1, 1);
constexpr Ipv4Address addressNobody(192, 168, 1, 99);
constexpr Ipv4Address subnetMask(255, 255, 255, 0);
constexpr uint16 listenPort = 80U;

// The bits of the amount of a connect step. The address is the first of connectNobody, connectOffSubnet, connectSecondNobody and connectThirdNobody
// that is set, and the peer's address otherwise.
constexpr uint32 connectNobody = 1U;
constexpr uint32 connectKeepAlive = 2U;
constexpr uint32 connectNoDelay = 4U;
constexpr uint32 connectOffSubnet = 8U;
constexpr uint32 connectSecondNobody = 16U;
constexpr uint32 connectThirdNobody = 32U;


constexpr auto BuildPlain() {
	return TcpIp::InterfaceBuilder().Clock<&DeadlineNowMs>().Random<&DeadlineRandom>().Tcp(4U).TcpListeners(1U).ArpPending(2U);
}


constexpr auto BuildOutOfOrder() {
	return TcpIp::InterfaceBuilder().Clock<&DeadlineNowMs>().Random<&DeadlineRandom>().Tcp(4U).TcpListeners(1U).ArpPending(2U).TcpOutOfOrder(4U);
}


constexpr auto BuildTimeWait() {
	return TcpIp::InterfaceBuilder().Clock<&DeadlineNowMs>().Random<&DeadlineRandom>().Tcp(4U).TcpListeners(1U).ArpPending(2U).TcpTimeWait(4U);
}


// A give-up of 95 s, which is not a multiple of the 10 s keep-alive interval: a keep-alive's give-up falls between two probes.
constexpr auto BuildShortGiveUp() {
	return TcpIp::InterfaceBuilder().Clock<&DeadlineNowMs>().Random<&DeadlineRandom>().Tcp(4U).TcpListeners(1U).ArpPending(2U).TcpGiveUpMs(95000U);
}


// Rings of 8 KB: a window larger than the restart window of the congestion control, so that the idle restart changes what is sent.
constexpr auto BuildBigRings() {
	return TcpIp::InterfaceBuilder().Clock<&DeadlineNowMs>().Random<&DeadlineRandom>().Tcp(4U, 8192U, 8192U).TcpListeners(1U).ArpPending(2U);
}


// No TIME-WAIT table: a connection that ends in TIME-WAIT, or a released one in FIN-WAIT-2, keeps its own slot and its own timer.
constexpr auto BuildNoTimeWait() {
	return TcpIp::InterfaceBuilder().Clock<&DeadlineNowMs>().Random<&DeadlineRandom>().Tcp(4U).TcpListeners(1U).ArpPending(2U).TcpTimeWait(0U);
}


constexpr auto BuildBoth() {
	return TcpIp::InterfaceBuilder()
		.Clock<&DeadlineNowMs>()
		.Random<&DeadlineRandom>()
		.Tcp(4U)
		.TcpListeners(1U)
		.ArpPending(2U)
		.TcpOutOfOrder(4U)
		.TcpTimeWait(4U);
}


// A link that logs every frame it accepts, with the millisecond of the send. It can drop every n-th frame after it is logged, and it can corrupt
// the last byte of every n-th frame, so that the receiver drops it on its checksum. It can hold every n-th frame back until the next frame that
// it takes has been delivered, so that the receiver sees the two in the other order, and it can deliver every n-th frame twice. The log keeps the
// frame in the order of the sends: a fault changes only what the receiver sees.
class LogLink : public SimulatedLink {
public:
	struct Logged {
		uint32 milliseconds = 0U;
		std::vector<uint8> bytes;

		bool operator==(const Logged& other) const = default;
	};


	std::vector<Logged> log;
	uint32 dropEvery = 0U;
	uint32 corruptEvery = 0U;
	uint32 reorderEvery = 0U;
	uint32 duplicateEvery = 0U;
	uint32 refuseEvery = 0U;


	explicit LogLink(MacAddress address) : SimulatedLink(address) {
	}


	ResultStatus SendFrame(std::span<const uint8> frame) override {
		// A link that is down transmits nothing, so its refused attempts do not count: the drop pattern is the same whether a stack retries them or not.
		if (!IsLinkUp()) {
			return ResultStatus::notReady;
		}

		attempts++;
		std::vector<uint8> bytes(frame.begin(), frame.end());
		if (corruptEvery != 0U && attempts % corruptEvery == 0U && bytes.size() > 60U) {
			bytes[bytes.size() - 1U] = static_cast<uint8>(bytes[bytes.size() - 1U] ^ 0x01U);
		}

		if (dropEvery != 0U && attempts % dropEvery == 0U) {
			log.push_back(Logged{ deadlineNowMs, Masked(bytes) });
			return ResultStatus::ok;
		}

		// A link that is up and refuses a frame: the sender gets busy, and nothing is delivered or logged.
		if (refuseEvery != 0U && attempts % refuseEvery == 0U) {
			return ResultStatus::busy;
		}

		if (reorderEvery != 0U && attempts % reorderEvery == 0U && held.empty()) {
			log.push_back(Logged{ deadlineNowMs, Masked(bytes) });
			held = bytes;
			return ResultStatus::ok;
		}

		ResultStatus status = SimulatedLink::SendFrame(std::span<const uint8>(bytes));
		if (status == ResultStatus::ok) {
			log.push_back(Logged{ deadlineNowMs, Masked(bytes) });
			if (duplicateEvery != 0U && attempts % duplicateEvery == 0U) {
				static_cast<void>(SimulatedLink::SendFrame(std::span<const uint8>(bytes)));
			}

			if (!held.empty()) {
				static_cast<void>(SimulatedLink::SendFrame(std::span<const uint8>(held)));
				held.clear();
			}
		}

		return status;
	}


	// The log keeps the frame as sent, with two fields masked: the identification of an IPv4 datagram and the header checksum that covers it. The
	// identification is a counter that a send advances before it is known to be taken (WriteIpv4Header runs before TransmitFrame), so a send that
	// the link refuses still moves it. A stack that is polled less often refuses fewer sends, and its next datagram carries another identification.
	// Everything else of the frame is compared as it is.
	static std::vector<uint8> Masked(const std::vector<uint8>& bytes) {
		std::vector<uint8> copy = bytes;
		if (copy.size() >= 26U && copy[12] == 0x08U && copy[13] == 0x00U) {
			copy[18] = 0U;
			copy[19] = 0U;
			copy[24] = 0U;
			copy[25] = 0U;
		}

		return copy;
	}


private:
	uint32 attempts = 0U;
	std::vector<uint8> held;
};


enum class StepKind : uint8 {
	listen,
	connect,
	accept,
	write,
	read,
	shutdownSend,
	close,
	abort,
	linkDown,
	linkUp,
	dropGateway
};


// One call of the application, or one change of a link, at a time that is an offset from the start of the run. stack is 0 or 1; amount is the
// number of bytes of a write or read, or the connect bits.
struct Step {
	uint32 atMs = 0U;
	StepKind kind = StepKind::listen;
	uint8 stack = 0U;
	uint32 amount = 0U;
};


using Script = std::vector<Step>;


void Add(Script& script, uint32 atMs, StepKind kind, uint8 stack, uint32 amount) {
	script.push_back(Step{ atMs, kind, stack, amount });
}


template <auto build>
class World {
public:
	using StackType = TcpIp::Interface<build>;


	LogLink linkOne{ macOne };
	LogLink linkTwo{ macTwo };
	StackType one{ linkOne };
	StackType two{ linkTwo };
	TcpIp::TcpSocket sockets[2]{};
	TcpIp::TcpListener listener{};


	World() {
		SimulatedLink::Connect(linkOne, linkTwo);
		linkOne.SetUp(true);
		linkTwo.SetUp(true);
		VHAL_CHECK_EQ(one.SetAddress(addressOne, subnetMask, addressTwo), ResultStatus::ok);
		VHAL_CHECK_EQ(two.SetAddress(addressTwo, subnetMask, addressOne), ResultStatus::ok);
	}


	StackType& Stack(uint8 index) {
		return index == 0U ? one : two;
	}


	LogLink& Link(uint8 index) {
		return index == 0U ? linkOne : linkTwo;
	}


	void Poll(uint8 index) {
		Stack(index).Poll();
	}


	bool HasWaiting(uint8 index) {
		return !Link(index).PeekFrame().empty();
	}


	void Listen() {
		Result<TcpIp::TcpListener> opened = two.ListenTcp(listenPort);
		VHAL_CHECK(!opened.IsErr());
		if (!opened.IsErr()) {
			listener = opened.Value();
		}
	}


	static Ipv4Address TargetOf(uint32 amount) {
		if ((amount & connectNobody) != 0U) {
			return addressNobody;
		}

		if ((amount & connectOffSubnet) != 0U) {
			return Ipv4Address(10, 0, 0, 5);
		}

		if ((amount & connectSecondNobody) != 0U) {
			return Ipv4Address(192, 168, 1, 98);
		}

		if ((amount & connectThirdNobody) != 0U) {
			return Ipv4Address(192, 168, 1, 97);
		}

		return addressTwo;
	}


	void Connect(uint32 amount) {
		TcpIp::TcpSocketSettings settings;
		settings.connectTimeoutMs = 30000U;
		settings.keepAliveMs = (amount & connectKeepAlive) != 0U ? 2000U : 0U;
		settings.noDelay = (amount & connectNoDelay) != 0U;
		Endpoint to{ TargetOf(amount), listenPort };
		Result<TcpIp::TcpSocket> opened = one.ConnectTcp(to, settings);
		if (!opened.IsErr()) {
			sockets[0] = opened.Value();
		}
	}


	void Accept() {
		Result<TcpIp::TcpSocket> accepted = two.AcceptTcp(listener);
		if (!accepted.IsErr()) {
			sockets[1] = accepted.Value();
		}
	}


	void Apply(const Step& step) {
		std::size_t owner = step.stack;
		switch (step.kind) {
			case StepKind::listen:
				Listen();
				break;
			case StepKind::connect:
				Connect(step.amount);
				break;
			case StepKind::accept:
				Accept();
				break;
			case StepKind::write: {
				std::vector<uint8> data(step.amount);
				for (std::size_t index = 0U; index < data.size(); index++) {
					data[index] = static_cast<uint8>(index * 7U + step.stack);
				}

				static_cast<void>(Stack(step.stack).SendTcp(sockets[owner], std::span<const uint8>(data)));
				break;
			}
			case StepKind::read: {
				std::array<uint8, 256> buffer{};
				std::size_t length = step.amount < buffer.size() ? step.amount : buffer.size();
				static_cast<void>(Stack(step.stack).ReceiveTcp(sockets[owner], std::span<uint8>(buffer.data(), length)));
				break;
			}
			case StepKind::shutdownSend:
				static_cast<void>(Stack(step.stack).ShutdownTcp(sockets[owner]));
				break;
			case StepKind::close:
				static_cast<void>(Stack(step.stack).CloseTcp(sockets[owner]));
				break;
			case StepKind::abort:
				static_cast<void>(Stack(step.stack).AbortTcp(sockets[owner]));
				break;
			case StepKind::linkDown:
				Link(step.stack).SetUp(false);
				break;
			case StepKind::linkUp:
				Link(step.stack).SetUp(true);
				break;
			case StepKind::dropGateway:
				// The same address with no gateway: the connections stay, and a peer off the subnet has no route.
				static_cast<void>(Stack(step.stack).SetAddress(step.stack == 0U ? addressOne : addressTwo, subnetMask, Ipv4Address()));
				break;
		}
	}


	// The state and the error of the connection that a stack holds (the socket of index). A stale handle reads as closed with notExist.
	void ReadState(uint8 index, TcpIp::TcpState& state, ResultStatus& error) {
		Result<TcpIp::TcpStatus> status = Stack(index).StatusOf(sockets[index]);
		if (status.IsErr()) {
			state = TcpIp::TcpState::closed;
			error = ResultStatus::notExist;
			return;
		}

		state = status.Value().state;
		error = status.Value().error;
	}


	bool Established(uint8 index) {
		Result<TcpIp::TcpStatus> status = Stack(index).StatusOf(sockets[index]);
		return !status.IsErr() && status.Value().state == TcpIp::TcpState::established;
	}
};


struct Mix {
	uint32 dropEvery = 0U;
	uint32 corruptEvery = 0U;
	uint32 reorderEvery = 0U;
	uint32 duplicateEvery = 0U;
	uint32 refuseEvery = 0U;
};


// A change of the state or the error of a stack's connection, as the driver sees it at the millisecond of its pass. A give-up sends no frame, so
// the states are compared too.
struct StateEvent {
	uint32 milliseconds = 0U;
	uint8 index = 0U;
	TcpIp::TcpState state = TcpIp::TcpState::closed;
	ResultStatus error = ResultStatus::ok;

	bool operator==(const StateEvent& other) const = default;
};


struct Outcome {
	std::vector<LogLink::Logged> framesOne;
	std::vector<LogLink::Logged> framesTwo;
	std::vector<StateEvent> states;
	std::size_t pollsOne = 0U;
	std::size_t pollsTwo = 0U;
	std::size_t zeroDeadlines = 0U;
	std::size_t pollsAfterQuiet = 0U;
	// Polls on a link that is up that come after three polls in a row, each with a deadline of 1 and no frame sent: the thread would spin.
	std::size_t spins = 0U;
};


// Runs the script from startMs to startMs + endMs. Every millisecond, both stacks are polled when everyMs is set. Otherwise a stack is polled when
// the script touches it at that time, when a frame waits on its link, or when its deadline has come, and the clock jumps to the next time that
// something of that kind is due. A poll that finds a deadline of 0 after the pass is counted in zeroDeadlines. Polls at or after quietFromMs are
// counted in pollsAfterQuiet.
// The steps in the order of their times. A step that is appended after a later one is still applied at its own time: the run walks the steps
// once, so an unsorted script would skip the steps that come after a later one.
Script Sorted(const Script& unsorted) {
	Script ordered = unsorted;
	std::stable_sort(ordered.begin(), ordered.end(), [](const Step& first, const Step& second) {
		return first.atMs < second.atMs;
	});
	return ordered;
}


template <auto build>
Outcome Drive(const Script& unsorted, const Mix& mix, bool everyMs, uint32 startMs, uint32 endMs, uint32 quietFromMs) {
	const Script script = Sorted(unsorted);
	deadlineNowMs = startMs;
	std::unique_ptr<World<build>> world = std::make_unique<World<build>>();
	world->linkOne.dropEvery = mix.dropEvery;
	world->linkOne.corruptEvery = mix.corruptEvery;
	world->linkOne.reorderEvery = mix.reorderEvery;
	world->linkOne.duplicateEvery = mix.duplicateEvery;
	world->linkOne.refuseEvery = mix.refuseEvery;
	world->linkTwo.refuseEvery = mix.refuseEvery;
	world->linkTwo.dropEvery = mix.dropEvery;
	world->linkTwo.corruptEvery = mix.corruptEvery;
	world->linkTwo.reorderEvery = mix.reorderEvery;
	world->linkTwo.duplicateEvery = mix.duplicateEvery;

	Outcome outcome;
	std::array<bool, 2> hasDue{ false, false };
	std::array<uint32, 2> oneRun{ 0U, 0U };
	std::array<TcpIp::TcpState, 2> lastState{ TcpIp::TcpState::closed, TcpIp::TcpState::closed };
	std::array<ResultStatus, 2> lastError{ ResultStatus::notExist, ResultStatus::notExist };
	std::array<uint32, 2> nextDue{ 0U, 0U };
	std::size_t next = 0U;
	uint32 offset = 0U;
	for (;;) {
		uint32 now = startMs + offset;
		deadlineNowMs = now;
		std::array<bool, 2> touched{ false, false };
		while (next < script.size() && script[next].atMs == offset) {
			world->Apply(script[next]);
			touched[script[next].stack] = true;
			next++;
		}

		for (uint8 index = 0U; index < 2U; index++) {
			bool due = everyMs || touched[index] || world->HasWaiting(index) || (hasDue[index] && Ticks::Reached(now, nextDue[index]));
			if (!due) {
				continue;
			}

			std::size_t sentBefore = world->Link(index).log.size();
			world->Poll(index);
			bool sent = world->Link(index).log.size() != sentBefore;
			if (index == 0U) {
				outcome.pollsOne++;
			} else {
				outcome.pollsTwo++;
			}

			if (offset >= quietFromMs) {
				outcome.pollsAfterQuiet++;
			}

			uint32 wait = world->Stack(index).MillisecondsToDeadline();
			if (wait == 0U) {
				outcome.zeroDeadlines++;
			}

			// Two deadlines of one millisecond in a row are two timers (a connect time-out and another one, for instance). Three in a row with
			// nothing sent, on a link that is up, is a thread that wakes for nothing.
			oneRun[index] = wait == 1U && !sent ? oneRun[index] + 1U : 0U;
			if (oneRun[index] >= 3U && world->Link(index).IsLinkUp()) {
				outcome.spins++;
			}


			hasDue[index] = wait != Ticks::NoDeadline;
			nextDue[index] = now + wait;
		}

		for (uint8 index = 0U; index < 2U; index++) {
			TcpIp::TcpState state = TcpIp::TcpState::closed;
			ResultStatus error = ResultStatus::notExist;
			world->ReadState(index, state, error);
			if (state != lastState[index] || error != lastError[index]) {
				outcome.states.push_back(StateEvent{ now, index, state, error });
				lastState[index] = state;
				lastError[index] = error;
			}
		}

		if (offset >= endMs) {
			break;
		}

		uint32 step = endMs - offset;
		if (everyMs) {
			step = 1U;
		} else {
			for (uint8 index = 0U; index < 2U; index++) {
				if (world->HasWaiting(index)) {
					step = 1U;
				}

				if (hasDue[index]) {
					step = std::min(step, Ticks::UntilReached(now, nextDue[index]));
				}
			}

			if (next < script.size()) {
				step = std::min(step, script[next].atMs - offset);
			}
		}

		if (step == 0U) {
			step = 1U;
		}

		offset += step;
	}

	outcome.framesOne = world->linkOne.log;
	outcome.framesTwo = world->linkTwo.log;
	return outcome;
}


// The scripts of the property. Each one is a list of steps, with the run's end.
struct NamedScript {
	const char* name;
	Script steps;
	uint32 endMs;
};


void AddTransfer(Script& script, uint32 startAt, uint32 endAt) {
	Add(script, startAt, StepKind::write, 0U, 1U);
	Add(script, startAt + 20U, StepKind::write, 0U, 100U);
	Add(script, startAt + 40U, StepKind::write, 0U, 3000U);
	Add(script, startAt + 60U, StepKind::write, 1U, 1U);
	Add(script, startAt + 80U, StepKind::write, 1U, 100U);
	Add(script, startAt + 100U, StepKind::write, 1U, 3000U);
	for (uint32 at = startAt + 120U; at < endAt; at += 25U) {
		Add(script, at, StepKind::read, 1U, 256U);
		Add(script, at + 5U, StepKind::read, 0U, 256U);
	}
}


Script OpenScript(uint32 amount) {
	Script script;
	Add(script, 0U, StepKind::listen, 1U, 0U);
	Add(script, 10U, StepKind::connect, 0U, amount);
	for (uint32 at = 50U; at <= 250U; at += 20U) {
		Add(script, at, StepKind::accept, 1U, 0U);
	}

	return script;
}


Script RandomScript(uint32 seed) {
	uint32 state = seed;
	Script script = OpenScript(0U);
	const std::array<uint32, 3> sizes{ 1U, 100U, 3000U };
	uint32 at = 300U;
	while (at < 20000U) {
		state = state * 1664525U + 1013904223U;
		uint32 pick = (state >> 8U) % 8U;
		uint8 stack = static_cast<uint8>((state >> 16U) % 2U);
		uint32 size = sizes[(state >> 20U) % sizes.size()];
		if (pick < 3U) {
			Add(script, at, StepKind::write, stack, size);
		} else if (pick < 6U) {
			Add(script, at, StepKind::read, stack, 16U + (size % 240U));
		} else if (pick == 6U) {
			Add(script, at, StepKind::linkDown, 0U, 0U);
			Add(script, at + 150U, StepKind::linkUp, 0U, 0U);
		}

		state = state * 1664525U + 1013904223U;
		at += 20U + (state >> 8U) % 180U;
	}

	return script;
}


// Output waits for a link that is down for 90 s, and the frames follow when it comes up.
Script LinkDownScript() {
	Script script = OpenScript(0U);
	Add(script, 300U, StepKind::write, 0U, 100U);
	Add(script, 500U, StepKind::linkDown, 0U, 0U);
	Add(script, 600U, StepKind::write, 0U, 1000U);
	Add(script, 90600U, StepKind::linkUp, 0U, 0U);
	return script;
}


std::vector<NamedScript> Scripts() {
	std::vector<NamedScript> scripts;

	Script transfer = OpenScript(0U);
	AddTransfer(transfer, 300U, 3500U);
	Add(transfer, 3500U, StepKind::close, 0U, 0U);
	Add(transfer, 3600U, StepKind::close, 1U, 0U);
	scripts.push_back(NamedScript{ "open, data both ways, close from A", transfer, 8000U });

	Script closeFromB = OpenScript(0U);
	AddTransfer(closeFromB, 300U, 1500U);
	Add(closeFromB, 1500U, StepKind::close, 1U, 0U);
	scripts.push_back(NamedScript{ "close from B", closeFromB, 8000U });

	Script slowReader = OpenScript(0U);
	for (uint32 at = 300U; at < 4000U; at += 400U) {
		Add(slowReader, at, StepKind::write, 0U, 3000U);
	}

	for (uint32 at = 500U; at < 9000U; at += 100U) {
		Add(slowReader, at, StepKind::read, 1U, 16U);
	}

	scripts.push_back(NamedScript{ "slow reader", slowReader, 12000U });

	Script zeroWindow = OpenScript(0U);
	Add(zeroWindow, 300U, StepKind::write, 0U, 3000U);
	Add(zeroWindow, 310U, StepKind::write, 0U, 3000U);
	Add(zeroWindow, 4000U, StepKind::read, 1U, 256U);
	Add(zeroWindow, 4100U, StepKind::read, 1U, 256U);
	scripts.push_back(NamedScript{ "zero window, reader wakes late", zeroWindow, 12000U });

	const std::array<uint32, 4> vanishAt{ 120U, 310U, 600U, 2000U };
	for (uint32 at : vanishAt) {
		Script vanish = OpenScript(0U);
		Add(vanish, 300U, StepKind::write, 0U, 3000U);
		Add(vanish, at, StepKind::linkDown, 1U, 0U);
		Add(vanish, 3000U, StepKind::write, 0U, 100U);
		static char names[4][64] = {};
		std::size_t which = at == 120U ? 0U : (at == 310U ? 1U : (at == 600U ? 2U : 3U));
		std::snprintf(names[which], sizeof(names[which]), "peer vanishes at %u", static_cast<unsigned>(at));
		scripts.push_back(NamedScript{ names[which], vanish, 90000U });
	}

	Script handshake = OpenScript(0U);
	Add(handshake, 0U, StepKind::linkDown, 0U, 0U);
	scripts.push_back(NamedScript{ "handshake, the answer is lost", handshake, 90000U });

	Script noAnswer = OpenScript(0U);
	Add(noAnswer, 0U, StepKind::linkDown, 1U, 0U);
	scripts.push_back(NamedScript{ "connect, no answer (time-out)", noAnswer, 40000U });

	Script arp = OpenScript(connectNobody);
	scripts.push_back(NamedScript{ "ARP without an answer", arp, 20000U });

	Script keepAlive = OpenScript(connectKeepAlive);
	Add(keepAlive, 300U, StepKind::write, 0U, 100U);
	Add(keepAlive, 5000U, StepKind::linkDown, 1U, 0U);
	scripts.push_back(NamedScript{ "keep-alive, peer silent", keepAlive, 90000U });

	// The probes are refused while the link is down, so they stop falling at the times of the interval and of the give-up.
	Script keepAliveRefused = OpenScript(connectKeepAlive);
	Add(keepAliveRefused, 5000U, StepKind::linkDown, 1U, 0U);
	Add(keepAliveRefused, 12000U, StepKind::linkDown, 0U, 0U);
	Add(keepAliveRefused, 15000U, StepKind::linkUp, 0U, 0U);
	scripts.push_back(NamedScript{ "keep-alive, probes refused", keepAliveRefused, 130000U });

	Script refusing = OpenScript(0U);
	AddTransfer(refusing, 300U, 2000U);
	Add(refusing, 400U, StepKind::linkDown, 0U, 0U);
	Add(refusing, 1600U, StepKind::linkUp, 0U, 0U);
	scripts.push_back(NamedScript{ "link refuses frames for 1.2 s", refusing, 12000U });

	// The window opens after the idle restart of the congestion window (RunIdle): the text that waits is sent in the window that the restart leaves.
	Script idleRestart = OpenScript(0U);
	Add(idleRestart, 300U, StepKind::write, 0U, 8192U);
	Add(idleRestart, 1000U, StepKind::write, 0U, 6000U);
	for (uint32 at = 8000U; at < 8025U; at++) {
		Add(idleRestart, at, StepKind::read, 1U, 256U);
	}

	scripts.push_back(NamedScript{ "idle restart, then the window opens", idleRestart, 14000U });

	// The peer goes silent during a close: the released connection gives up at its give-up time, and a reset goes out then.
	Script giveUp = OpenScript(0U);
	Add(giveUp, 300U, StepKind::write, 0U, 100U);
	Add(giveUp, 500U, StepKind::linkDown, 1U, 0U);
	Add(giveUp, 1000U, StepKind::close, 0U, 0U);
	scripts.push_back(NamedScript{ "released, the peer silent until give-up", giveUp, 130000U });

	// Output waits for a link that is down for 90 s, and the frames follow when it comes up.
	scripts.push_back(NamedScript{ "link down 90 s with text waiting", LinkDownScript(), 91000U });

	// The frames of a transfer come reordered and duplicated, with the mixes that hold frames back and deliver them twice.
	Script reorder = OpenScript(0U);
	AddTransfer(reorder, 300U, 3500U);
	Add(reorder, 3500U, StepKind::close, 0U, 0U);
	Add(reorder, 3600U, StepKind::close, 1U, 0U);
	scripts.push_back(NamedScript{ "transfer, reordered and duplicated", reorder, 8000U });

	// A connection that ends in TIME-WAIT while its four-tuple is kept, and a new connection to the same listener while that entry stands.
	Script reconnect = OpenScript(0U);
	AddTransfer(reconnect, 300U, 1500U);
	Add(reconnect, 1500U, StepKind::close, 0U, 0U);
	Add(reconnect, 1600U, StepKind::close, 1U, 0U);
	Add(reconnect, 3000U, StepKind::connect, 0U, 0U);
	for (uint32 at = 3050U; at <= 3250U; at += 20U) {
		Add(reconnect, at, StepKind::accept, 1U, 0U);
	}

	Add(reconnect, 3300U, StepKind::write, 0U, 300U);
	scripts.push_back(NamedScript{ "reconnect while a TIME-WAIT entry stands", reconnect, 8000U });

	// The peer's answer to the SYN,ACK is lost on its way back: the listener keeps a half-open connection until its handshake time-out (10 s).
	Script halfOpen = OpenScript(0U);
	Add(halfOpen, 12U, StepKind::linkDown, 0U, 0U);
	scripts.push_back(NamedScript{ "listener, half-open connection", halfOpen, 40000U });

	// The gateway is removed while a SYN to a host off the subnet waits: no route is left, so no segment can go out until the connect time-out.
	Script noRoute = OpenScript(connectOffSubnet);
	Add(noRoute, 300U, StepKind::dropGateway, 0U, 0U);
	scripts.push_back(NamedScript{ "gateway removed, SYN has no route", noRoute, 40000U });

	// Three connects to hosts that do not answer: the third one finds the ARP table full, and its SYN waits for a free place.
	Script full = OpenScript(connectNobody);
	Add(full, 11U, StepKind::connect, 0U, connectSecondNobody);
	Add(full, 12U, StepKind::connect, 0U, connectThirdNobody);
	scripts.push_back(NamedScript{ "three connects, ARP table full", full, 20000U });

	Script noDelay = OpenScript(connectNoDelay);
	AddTransfer(noDelay, 300U, 2000U);
	scripts.push_back(NamedScript{ "no Nagle", noDelay, 8000U });

	for (uint32 seed : { 1U, 2U, 3U }) {
		Script random = RandomScript(seed);
		std::stable_sort(random.begin(), random.end(), [](const Step& first, const Step& second) {
			return first.atMs < second.atMs;
		});
		static char randomNames[3][32] = {};
		std::size_t which = seed - 1U;
		std::snprintf(randomNames[which], sizeof(randomNames[which]), "random, seed %u", static_cast<unsigned>(seed));
		scripts.push_back(NamedScript{ randomNames[which], random, 20000U });
	}

	return scripts;
}


// The fault mixes of the property: no fault, a lost frame in seven, one in three, a corrupted frame in five, a frame held back in four until the
// next one is delivered, and a frame delivered twice in five. The link delivers at the send, so a held frame is released by the next send, which
// both runs make at the same millisecond: the frames can be compared as they are.
std::array<Mix, 7> Mixes() {
	return { Mix{ 0U, 0U }, Mix{ 7U, 0U }, Mix{ 3U, 0U }, Mix{ 0U, 5U }, Mix{ 0U, 0U, 4U, 0U }, Mix{ 0U, 0U, 0U, 5U }, Mix{ 0U, 0U, 0U, 0U, 3U } };
}


// The polls of the deadline run are bounded: no more than one poll per 50 ms and stack, and a constant. A thread that wakes every millisecond for
// a refused link or an unanswered ARP exceeds it.
void CheckSame(const char* builderName, const char* name, uint32 mixIndex, const Outcome& every, const Outcome& deadline, uint32 endMs) {
	std::printf("%-10s %-36s mix %u: polls every ms %zu / %zu, deadline %zu / %zu, frames %zu / %zu\n", builderName, name,
		static_cast<unsigned>(mixIndex), every.pollsOne, every.pollsTwo, deadline.pollsOne, deadline.pollsTwo, every.framesOne.size(),
		every.framesTwo.size());
	std::fflush(stdout);
	VHAL_CHECK(!every.framesOne.empty());
	VHAL_CHECK(every.framesOne == deadline.framesOne);
	VHAL_CHECK(every.framesTwo == deadline.framesTwo);
	VHAL_CHECK(every.states == deadline.states);
	VHAL_CHECK(deadline.zeroDeadlines == 0U);
	VHAL_CHECK(deadline.pollsOne <= endMs / 50U + 100U);
	VHAL_CHECK(deadline.pollsTwo <= endMs / 50U + 100U);
	VHAL_CHECK(deadline.spins == 0U);
}


// The scripts that run from startMs on the clock. The long ones (over 20 s) run only when longRuns is set, and then with no fault mix but the first:
// their every-millisecond reference costs a poll per millisecond.
// The mixes that a run takes, by their index in Mixes(). Every builder takes a different set, so that the runs of all of them fit in the time of
// a debug build.
template <auto build>
void CheckProperty(const char* builderName, uint32 startMs, bool longRuns, const std::vector<uint32>& mixIndexes) {
	std::vector<NamedScript> scripts = Scripts();
	std::array<Mix, 7> mixes = Mixes();
	for (const NamedScript& named : scripts) {
		if (named.endMs > 20000U && !longRuns) {
			continue;
		}

		for (uint32 index : mixIndexes) {
			if (index != 0U && named.endMs > 20000U) {
				continue;
			}

			Outcome every = Drive<build>(named.steps, mixes[index], true, startMs, named.endMs, named.endMs);
			Outcome deadline = Drive<build>(named.steps, mixes[index], false, startMs, named.endMs, named.endMs);
			CheckSame(builderName, named.name, index, every, deadline, named.endMs);
		}
	}
}


// An established connection, with the peer's listener, and with the optional bits of connect.
template <auto build>
void Establish(World<build>& world, uint32 amount) {
	world.Listen();
	world.Connect(amount);
	for (uint32 step = 0U; step < 2000U && !(world.Established(0U) && world.Established(1U)); step++) {
		deadlineNowMs++;
		world.Poll(0U);
		world.Poll(1U);
		world.Accept();
	}

	VHAL_CHECK(world.Established(0U));
	VHAL_CHECK(world.Established(1U));
}


// The exactness of one deadline: the watched stack's link sends nothing before its value, and at the value it sends (the time-out, the ARP
// request or the keep-alive). The clock is moved one millisecond at a time, and both stacks are polled at each millisecond.
template <auto build>
void CheckExactFrame(World<build>& world, uint8 watched, const char* name) {
	uint32 wait = world.Stack(watched).MillisecondsToDeadline();
	std::printf("exact %-40s value %u at %u\n", name, static_cast<unsigned>(wait), static_cast<unsigned>(deadlineNowMs));
	VHAL_CHECK(wait != Ticks::NoDeadline);
	VHAL_CHECK(wait >= 1U);
	if (wait == Ticks::NoDeadline || wait == 0U || wait > 200000U) {
		return;
	}

	std::size_t before = world.Link(watched).log.size();
	for (uint32 step = 1U; step < wait; step++) {
		deadlineNowMs++;
		world.Poll(0U);
		world.Poll(1U);
		if (world.Link(watched).log.size() != before) {
			break;
		}
	}

	VHAL_CHECK_EQ(world.Link(watched).log.size(), before);
	if (world.Link(watched).log.size() != before) {
		return;
	}

	deadlineNowMs++;
	world.Poll(0U);
	world.Poll(1U);
	VHAL_CHECK(world.Link(watched).log.size() > before);
	VHAL_CHECK(world.Stack(watched).MillisecondsToDeadline() != 0U);
}


// The clock moves to target one millisecond at a time, and both stacks are polled at each one.
template <auto build>
void StepTo(World<build>& world, uint32 target) {
	while (deadlineNowMs != target) {
		deadlineNowMs++;
		world.Poll(0U);
		world.Poll(1U);
	}
}


template <auto build>
uint32 ValueOf(World<build>& world, uint8 index) {
	return world.Stack(index).MillisecondsToDeadline();
}


// The error of the connection that the stack one holds (the stored error, ok while it lives).
template <auto build>
ResultStatus ErrorOf(World<build>& world) {
	Result<TcpIp::TcpStatus> status = world.one.StatusOf(world.sockets[0]);
	VHAL_CHECK(!status.IsErr());
	return status.IsErr() ? ResultStatus::notExist : status.Value().error;
}


// Makes the ARP entry of the peer known: one connection is opened and aborted, so that the next SYN goes out at once.
template <auto build>
void LearnArp(World<build>& world) {
	Establish(world, 0U);
	VHAL_CHECK_EQ(world.one.AbortTcp(world.sockets[0]), ResultStatus::ok);
	VHAL_CHECK_EQ(world.two.AbortTcp(world.sockets[1]), ResultStatus::ok);
	StepTo(world, deadlineNowMs + 100U);
}


// A timer that ends a connection with no frame: its deadline is the lifetime once it starts, it is 1 ms at the millisecond before the end,
// and nothing is due after the end.
template <auto build>
void CheckExpiry(World<build>& world, uint8 index, uint32 lifetimeMs) {
	uint32 started = deadlineNowMs;
	while (ValueOf(world, index) != lifetimeMs && deadlineNowMs - started < 5000U) {
		deadlineNowMs++;
		world.Poll(0U);
		world.Poll(1U);
	}

	VHAL_CHECK_EQ(ValueOf(world, index), lifetimeMs);
	uint32 begin = deadlineNowMs;
	StepTo(world, begin + lifetimeMs - 1U);
	VHAL_CHECK_EQ(ValueOf(world, index), 1U);
	StepTo(world, begin + lifetimeMs);
	VHAL_CHECK_EQ(ValueOf(world, index), Ticks::NoDeadline);
}


template <auto build>
void CheckRetransmissionExact(uint32 startMs) {
	deadlineNowMs = startMs;
	std::unique_ptr<World<build>> world = std::make_unique<World<build>>();
	Establish(*world, 0U);
	world->linkTwo.SetUp(false);
	std::vector<uint8> data(100U, 0x5AU);
	VHAL_CHECK(world->one.SendTcp(world->sockets[0], std::span<const uint8>(data)).IsErr() == false);
	CheckExactFrame(*world, 0U, "retransmission after the peer vanished");
}


template <auto build>
void CheckArpRetryExact(uint32 startMs) {
	deadlineNowMs = startMs;
	std::unique_ptr<World<build>> world = std::make_unique<World<build>>();
	world->Connect(connectNobody);
	CheckExactFrame(*world, 0U, "ARP retry, nobody answers");
}


template <auto build>
void CheckKeepAliveExact(uint32 startMs) {
	deadlineNowMs = startMs;
	std::unique_ptr<World<build>> world = std::make_unique<World<build>>();
	Establish(*world, connectKeepAlive);
	CheckExactFrame(*world, 0U, "keep-alive after the handshake");
}


// An idle established connection without keep-alive costs no poll in ten minutes after it is quiet.
void CheckIdleCostsNothing() {
	Script script = OpenScript(0U);
	AddTransfer(script, 300U, 1000U);
	Outcome outcome = Drive<&BuildPlain>(script, Mix{}, false, 0U, 600000U + 2000U, 2000U);
	std::printf("idle, ten minutes: polls after 2 s %zu\n", outcome.pollsAfterQuiet);
	VHAL_CHECK(outcome.pollsAfterQuiet == 0U);
}


template <auto build>
void CheckDelayedAck(uint32 startMs) {
	deadlineNowMs = startMs;
	std::unique_ptr<World<build>> world = std::make_unique<World<build>>();
	Establish(*world, 0U);
	std::vector<uint8> data(100U, 0x3CU);
	VHAL_CHECK(!world->one.SendTcp(world->sockets[0], std::span<const uint8>(data)).IsErr());
	world->Poll(0U);
	world->Poll(1U);
	CheckExactFrame(*world, 1U, "delayed ACK of the peer");
}


template <auto build>
void CheckZeroWindowProbe(uint32 startMs) {
	deadlineNowMs = startMs;
	std::unique_ptr<World<build>> world = std::make_unique<World<build>>();
	Establish(*world, 0U);
	std::vector<uint8> full(2048U, 0x11U);
	VHAL_CHECK(!world->one.SendTcp(world->sockets[0], std::span<const uint8>(full)).IsErr());
	StepTo(*world, deadlineNowMs + 50U);
	std::vector<uint8> more(100U, 0x22U);
	VHAL_CHECK(!world->one.SendTcp(world->sockets[0], std::span<const uint8>(more)).IsErr());
	CheckExactFrame(*world, 0U, "zero-window probe");
}


template <auto build>
void CheckSynRetransmission(uint32 startMs) {
	deadlineNowMs = startMs;
	std::unique_ptr<World<build>> world = std::make_unique<World<build>>();
	LearnArp(*world);
	world->linkTwo.SetUp(false);
	world->Connect(0U);
	CheckExactFrame(*world, 0U, "SYN retransmission");
}


template <auto build>
void CheckSynAckRetransmission(uint32 startMs) {
	deadlineNowMs = startMs;
	std::unique_ptr<World<build>> world = std::make_unique<World<build>>();
	LearnArp(*world);
	world->Connect(0U);
	world->linkOne.SetUp(false);
	world->Poll(1U);
	CheckExactFrame(*world, 1U, "SYN,ACK retransmission");
}


template <auto build>
void CheckConnectTimeout(uint32 startMs) {
	deadlineNowMs = startMs;
	std::unique_ptr<World<build>> world = std::make_unique<World<build>>();
	LearnArp(*world);
	world->linkTwo.SetUp(false);
	uint32 opened = deadlineNowMs;
	world->Connect(0U);
	StepTo(*world, opened + 29999U);
	VHAL_CHECK(ErrorOf(*world) == ResultStatus::ok);
	StepTo(*world, opened + 30000U);
	VHAL_CHECK(ErrorOf(*world) == ResultStatus::connectionTimedOut);
}


template <auto build>
void CheckGiveUp(uint32 startMs) {
	deadlineNowMs = startMs;
	std::unique_ptr<World<build>> world = std::make_unique<World<build>>();
	Establish(*world, 0U);
	world->linkTwo.SetUp(false);
	uint32 sent = deadlineNowMs;
	std::vector<uint8> data(100U, 0x44U);
	VHAL_CHECK(!world->one.SendTcp(world->sockets[0], std::span<const uint8>(data)).IsErr());
	StepTo(*world, sent + 99999U);
	VHAL_CHECK(ErrorOf(*world) == ResultStatus::ok);
	StepTo(*world, sent + 100000U);
	VHAL_CHECK(ErrorOf(*world) == ResultStatus::connectionTimedOut);
}


// Keep-alive with the peer silent: the first probe, then one every 10 s, and the give-up at the first probe's time plus the give-up time.
template <auto build>
void CheckKeepAliveSilentPeer(uint32 startMs) {
	deadlineNowMs = startMs;
	std::unique_ptr<World<build>> world = std::make_unique<World<build>>();
	Establish(*world, connectKeepAlive);
	world->linkTwo.SetUp(false);
	CheckExactFrame(*world, 0U, "keep-alive, first probe");
	uint32 firstSent = deadlineNowMs;
	CheckExactFrame(*world, 0U, "keep-alive, interval");
	StepTo(*world, firstSent + 99999U);
	VHAL_CHECK(ErrorOf(*world) == ResultStatus::ok);
	StepTo(*world, firstSent + 100000U);
	VHAL_CHECK(ErrorOf(*world) == ResultStatus::connectionTimedOut);
}


template <auto build>
void CheckTimeWaitExpiry(uint32 startMs) {
	deadlineNowMs = startMs;
	std::unique_ptr<World<build>> world = std::make_unique<World<build>>();
	Establish(*world, 0U);
	VHAL_CHECK_EQ(world->one.CloseTcp(world->sockets[0]), ResultStatus::ok);
	StepTo(*world, deadlineNowMs + 50U);
	VHAL_CHECK_EQ(world->two.CloseTcp(world->sockets[1]), ResultStatus::ok);
	CheckExpiry(*world, 0U, 60000U);
}


template <auto build>
void CheckFinWait2Expiry(uint32 startMs) {
	deadlineNowMs = startMs;
	std::unique_ptr<World<build>> world = std::make_unique<World<build>>();
	Establish(*world, 0U);
	VHAL_CHECK_EQ(world->one.CloseTcp(world->sockets[0]), ResultStatus::ok);
	CheckExpiry(*world, 0U, 60000U);
}


// The half-open connection of a listener, with a handshake time-out of 5 s: its SYN,ACK goes unanswered, and the connection ends 5 s after it
// was opened, with nothing due after that.
template <auto build>
void CheckListenerHandshakeTimeout(uint32 startMs) {
	deadlineNowMs = startMs;
	std::unique_ptr<World<build>> world = std::make_unique<World<build>>();
	LearnArp(*world);
	VHAL_CHECK_EQ(world->two.CloseTcpListener(world->listener), ResultStatus::ok);
	TcpIp::TcpListenerSettings settings;
	settings.handshakeTimeoutMs = 5000U;
	Result<TcpIp::TcpListener> opened = world->two.ListenTcp(listenPort, settings);
	VHAL_CHECK(!opened.IsErr());
	if (opened.IsErr()) {
		return;
	}

	world->listener = opened.Value();
	world->Connect(0U);
	world->linkOne.SetUp(false);
	while (ValueOf(*world, 1U) == Ticks::NoDeadline && deadlineNowMs - startMs < 5000U) {
		deadlineNowMs++;
		world->Poll(0U);
		world->Poll(1U);
	}

	uint32 opening = deadlineNowMs;
	StepTo(*world, opening + 4999U);
	VHAL_CHECK(ValueOf(*world, 1U) != Ticks::NoDeadline);
	StepTo(*world, opening + 5000U);
	VHAL_CHECK_EQ(ValueOf(*world, 1U), Ticks::NoDeadline);
}


template <auto build>
void CheckTimerAlone(uint32 startMs) {
	CheckDelayedAck<build>(startMs);
	CheckZeroWindowProbe<build>(startMs);
	CheckSynRetransmission<build>(startMs);
	CheckSynAckRetransmission<build>(startMs);
	CheckConnectTimeout<build>(startMs);
	CheckGiveUp<build>(startMs);
	CheckKeepAliveSilentPeer<build>(startMs);
	CheckListenerHandshakeTimeout<build>(startMs);
}


// A link that is down does not wake the thread by a clock: over 90 s of a cut link with text waiting, only the connection's own timers do. The link
// wakes it when it comes up, and the script of the property shows that the frames then follow at once.
void CheckLinkDownSleeps() {
	Outcome outcome = Drive<&BuildPlain>(LinkDownScript(), Mix{}, false, 0U, 91000U, 91000U);
	std::printf("link down 90 s, deadline run polls %zu\n", outcome.pollsOne);
	VHAL_CHECK(outcome.pollsOne <= 40U);
}


// The walk that follows the deadline alone. From a cut in the middle of each script the steps stop, and both stacks are polled only at their own
// deadlines and when a frame waits, for 200 s. The walk stays within the bound of polls, no deadline is 0 after a pass, and no stack spins. A walk
// may end in NoDeadline, or in a deadline that lies ahead, such as a keep-alive that runs on.
template <auto build>
void CheckWalk(const char* builderName) {
	const uint32 walkMs = 200000U;
	std::vector<NamedScript> scripts = Scripts();
	for (const NamedScript& named : scripts) {
		for (uint32 cut : { 1000U, 4000U, 9000U }) {
			Script prefix;
			for (const Step& step : named.steps) {
				if (step.atMs <= cut) {
					prefix.push_back(step);
				}
			}

			Outcome walk = Drive<build>(prefix, Mix{}, false, 0U, cut + walkMs, cut);
			std::printf("walk %-10s %-36s from %5u: polls %zu / %zu, spins %zu, zero %zu\n", builderName, named.name, static_cast<unsigned>(cut), walk.pollsOne,
				walk.pollsTwo, walk.spins, walk.zeroDeadlines);
			std::fflush(stdout);
			VHAL_CHECK(walk.zeroDeadlines == 0U);
			VHAL_CHECK(walk.spins == 0U);
			VHAL_CHECK(walk.pollsAfterQuiet <= 2U * (walkMs / 50U) + 200U);
		}
	}
}


// The peer's ARP entry expires while the connection is idle, 300 s after its last use: the next write sends an ARP request, and the frames of the
// every-millisecond run and the deadline run are equal. The run takes 303 s of the clock, so only the plain builder runs it.
template <auto build>
void CheckArpExpiry(uint32 startMs) {
	Script script = OpenScript(0U);
	Add(script, 300U, StepKind::write, 0U, 100U);
	Add(script, 320U, StepKind::read, 1U, 256U);
	Add(script, 301500U, StepKind::write, 0U, 100U);
	Add(script, 301520U, StepKind::read, 1U, 256U);
	Outcome every = Drive<build>(script, Mix{}, true, startMs, 303000U, 303000U);
	Outcome deadline = Drive<build>(script, Mix{}, false, startMs, 303000U, 303000U);
	CheckSame("plain", "ARP entry expires while idle", 0U, every, deadline, 303000U);
	bool asked = false;
	for (const LogLink::Logged& frame : every.framesOne) {
		bool arp = frame.bytes.size() >= 14U && frame.bytes[12] == 0x08U && frame.bytes[13] == 0x06U;
		if (arp && frame.milliseconds - startMs >= 301000U) {
			asked = true;
		}
	}

	VHAL_CHECK(asked);
}


// The keep-alive gives up at the first probe's time plus the give-up time, 95 s here, which is not a multiple of the probe interval (10 s). With
// the probes unanswered from 200 ms on, the give-up falls between two probes, and the deadline must wake the thread for it.
template <auto build>
void CheckKeepAliveGiveUpOffGrid() {
	Script silent = OpenScript(connectKeepAlive);
	Add(silent, 200U, StepKind::linkDown, 1U, 0U);
	Outcome every = Drive<build>(silent, Mix{}, true, 0U, 100000U, 100000U);
	Outcome deadline = Drive<build>(silent, Mix{}, false, 0U, 100000U, 100000U);
	CheckSame("giveup95", "keep-alive, give-up off the probe grid", 0U, every, deadline, 100000U);
	bool gaveUp = false;
	for (const StateEvent& event : every.states) {
		if (event.error == ResultStatus::connectionTimedOut) {
			gaveUp = true;
		}
	}

	VHAL_CHECK(gaveUp);
}


void CheckNoDeadlineWhenIdle() {
	deadlineNowMs = 500U;
	std::unique_ptr<World<&BuildPlain>> world = std::make_unique<World<&BuildPlain>>();
	VHAL_CHECK(world->one.MillisecondsToDeadline() == Ticks::NoDeadline);
	VHAL_CHECK(world->two.MillisecondsToDeadline() == Ticks::NoDeadline);
}


}


int main() {
	// The clock starts 4.096 s before its 32-bit wrap, so that the scripts cross it.
	const uint32 nearWrap = 0xFFFFF000U;
	const std::vector<uint32> allMixes{ 0U, 1U, 2U, 3U, 4U, 5U, 6U };
	const std::vector<uint32> someMixes{ 0U, 2U, 4U, 5U };
	CheckProperty<&BuildPlain>("plain", 0U, true, allMixes);
	CheckProperty<&BuildOutOfOrder>("ooo", 0U, false, someMixes);
	CheckProperty<&BuildTimeWait>("tw", 0U, false, someMixes);
	CheckProperty<&BuildBoth>("both", 0U, false, someMixes);
	CheckProperty<&BuildBigRings>("big", 0U, false, someMixes);
	CheckProperty<&BuildPlain>("wrap", nearWrap, false, { 0U, 4U });
	CheckArpExpiry<&BuildPlain>(nearWrap);
	CheckKeepAliveGiveUpOffGrid<&BuildShortGiveUp>();
	CheckWalk<&BuildPlain>("plain");
	CheckWalk<&BuildBoth>("both");
	CheckNoDeadlineWhenIdle();
	CheckLinkDownSleeps();
	CheckIdleCostsNothing();
	CheckRetransmissionExact<&BuildPlain>(1000U);
	CheckRetransmissionExact<&BuildPlain>(0xFFFFFF00U);
	CheckArpRetryExact<&BuildPlain>(1000U);
	CheckArpRetryExact<&BuildPlain>(0xFFFFFF00U);
	CheckKeepAliveExact<&BuildPlain>(1000U);
	CheckKeepAliveExact<&BuildPlain>(0xFFFFFF00U);
	CheckTimerAlone<&BuildPlain>(1000U);
	CheckTimerAlone<&BuildPlain>(0xFFFFFF00U);
	CheckTimeWaitExpiry<&BuildNoTimeWait>(1000U);
	CheckTimeWaitExpiry<&BuildNoTimeWait>(0xFFFFFF00U);
	CheckFinWait2Expiry<&BuildNoTimeWait>(1000U);
	CheckFinWait2Expiry<&BuildNoTimeWait>(0xFFFFFF00U);
	return VhalCheck::Finish("TestInterfaceDeadline");
}
