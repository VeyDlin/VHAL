#include "TcpConnectionTestSupport.h"
#include <VhalCheck.h>
#include <Protocols/Network/TcpIp/TcpConnection.h>
#include <Protocols/Network/TcpIp/TcpSegment.h>
#include <Protocols/Network/TcpIp/TcpSocket.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <cstdio>
#include <deque>
#include <span>
#include <vector>


// Two connections against each other: a simultaneous open (there is no listener yet, so neither side is passive), a channel of this test that
// carries whole segments with their data, and both sides sending 200 KB of a pattern at once through rings of 2048 bytes, reading in uneven
// pieces, and then closing. The channel loses, delays and duplicates frames with the chances of a mix, drawn from a seeded xorshift. A delayed
// frame arrives up to 300 ms late, which reorders it behind the frames that follow. The clock is the test's own. It moves to the next arrival
// or by one millisecond, whichever is first: TcpConnection has no NextDeadline (it is the interface's step 4), so the timers are polled each
// millisecond, which is the granularity of the clock.
//
// Expected values are worked out here, not taken from the connection. The data is identical when both sides hold the 204800 bytes of the
// pattern of the other side, in order. Both sides end closed or in TIME-WAIT, with no error. Each fault that the mix asks for fired at least
// once. The simulated time stays below the bound derived in the comment of timeBoundMs. The loop of NextSegment and Sent in one step ends
// within stepLimit segments, so an endless loop fails the test instead of hanging it.
using TcpIp::TcpConnection;
using TcpIp::TcpSegment;
using TcpIp::TcpSocketSettings;
using TcpIp::TcpState;


namespace {


// 200 KB each way.
constexpr uint32 pairBytes = 204800U;

// The largest piece that one Send or Receive call takes, in the uneven writes and reads.
constexpr uint32 maximumWritePiece = 1000U;
constexpr uint32 maximumReadPiece = 700U;

// The link is an MTU of 576 bytes, so a segment is at most 536 bytes of data. Smaller segments keep several of them in flight in a 2048-byte
// window, so that a reordered frame makes a gap, which a one-segment-in-flight run would hardly make.
constexpr uint16 linkSegmentBytes = 536U;

// The one-way delay of every frame, and the extra delay of a delayed frame (1 to 300 ms).
constexpr uint32 linkDelayMs = 20U;
constexpr uint32 delayExtraMaxMs = 300U;

// The segments one side may take in one step. A loop that is still giving segments after this many fails the test.
constexpr uint32 stepLimit = 256U;

// A run that is still going at this time did not finish, and fails.
constexpr uint32 hardStopMs = 1000000U;

// The bound on the simulated time at which both sides are closed or in TIME-WAIT, derived as follows. Without faults the 200 KB arrive in
// blocks of at most 1024 bytes: the sender has at most the 2048-byte window in flight, and a window update or the delayed ACK (200 ms, RFC 9293
// 3.8.6.3) moves it on, so one block costs at most 200 ms + 2 * 20 ms of round trip = 240 ms. That is 200 * 240 ms = 48 s. A lost frame costs at
// most one retransmission time-out of 2 s (the time-out after one back-off, from the minimum of 200 ms); a delayed frame costs at most 300 ms,
// inside that. The segments are 536 bytes, so each direction carries at most 382 data segments, and with their ACKs and retransmissions a run has
// at most 2000 frames. Each kind of fault takes at most 5 % of the frames, so a run has at most 3 * 100 = 300 faults, and their time is at most
// 300 * 2 s = 600 s. The bound is 48 s + 600 s = 648 s. The close, two round trips and the FIN time-outs, lies inside it.
constexpr uint32 timeBoundMs = 648000U;

// The chances of the faults of one run, in permille of the frames.
struct FaultMix {
	uint32 lossPermille = 0U;
	uint32 delayPermille = 0U;
	uint32 duplicatePermille = 0U;
};


// The xorshift32 generator of the test. A seed of zero is replaced by one, since zero is its fixed point.
class Random {
private:
	uint32 state = 1U;


public:
	explicit Random(uint32 seed) {
		state = seed == 0U ? 1U : seed;
	}


	uint32 Next() {
		state ^= state << 13U;
		state ^= state >> 17U;
		state ^= state << 5U;
		return state;
	}


	bool Chance(uint32 permille) {
		return Next() % 1000U < permille;
	}


	uint32 Between(uint32 low, uint32 high) {
		return low + Next() % (high - low + 1U);
	}
};


// One frame in the channel: its header, its data, the time it arrives, and the side it goes to.
struct Frame {
	TcpSegment header;
	std::vector<uint8> data;
	uint32 arrivalMs = 0U;
	uint32 toSide = 0U;
};


// The result of one run, which the test checks.
struct Outcome {
	bool timedOut = false;
	bool stepLimitHit = false;
	bool copyShort = false;
	uint32 lost = 0U;
	uint32 delayed = 0U;
	uint32 duplicated = 0U;
	uint32 finishMs = 0U;
	uint32 received[2] = { 0U, 0U };
	bool dataWrong[2] = { false, false };
	TcpState state[2] = { TcpState::closed, TcpState::closed };
	ResultStatus error[2] = { ResultStatus::ok, ResultStatus::ok };
};


// The byte of the pattern that side direction writes at position index. The period 251 is prime, so the pattern does not repeat at the ring
// size, and the two directions differ.
uint8 PatternByte(uint32 index, uint32 direction) {
	return static_cast<uint8>((index * 7U + 13U * direction) % 251U);
}


class Simulation {
private:
	uint32 seed = 0U;
	FaultMix mix;
	Random faults{ 1U };
	Random writes[2] = { Random(1U), Random(1U) };
	Random reads[2] = { Random(1U), Random(1U) };
	TcpConnection connections[2];
	std::vector<uint8> sendMemory[2];
	std::vector<uint8> receiveMemory[2];
	std::deque<Frame> frames;
	uint32 now = 0U;
	uint32 written[2] = { 0U, 0U };
	bool shutdownSent[2] = { false, false };
	Outcome outcome;


public:
	Simulation(uint32 runSeed, const FaultMix& faultMix) : seed(runSeed), mix(faultMix), faults(runSeed * 7919U + 17U), writes{ Random(runSeed * 31U + 1U), Random(runSeed * 31U + 2U) }, reads{ Random(runSeed * 37U + 5U), Random(runSeed * 37U + 6U) } {
		sendMemory[0].resize(TcpConnectionTest::ringBytes);
		sendMemory[1].resize(TcpConnectionTest::ringBytes);
		receiveMemory[0].resize(TcpConnectionTest::ringBytes);
		receiveMemory[1].resize(TcpConnectionTest::ringBytes);
	}


	// Runs the simulation to the end, or to the hard stop. Returns what happened.
	Outcome Run() {
		// The initial sequence numbers wrap past 2^32 during the run: side 0 at 131072 bytes, side 1 at 65536 bytes, for every seed.
		uint32 initial[2] = { 0xFFFE0000U + seed * 0x1000U, 0xFFFF0000U - seed * 0x1000U };
		TcpConnection::TcpLimits limits = TcpConnectionTest::testLimits;
		limits.maximumSendSegmentBytes = linkSegmentBytes;
		connections[0].Attach(sendMemory[0], receiveMemory[0]);
		connections[0].OpenActive(TcpConnectionTest::ourEndpoint, TcpConnectionTest::peerEndpoint, initial[0], linkSegmentBytes, TcpSocketSettings(), limits, now);
		connections[1].Attach(sendMemory[1], receiveMemory[1]);
		connections[1].OpenActive(TcpConnectionTest::peerEndpoint, TcpConnectionTest::ourEndpoint, initial[1], linkSegmentBytes, TcpSocketSettings(), limits, now);

		while (true) {
			DeliverArrivals();
			ApplicationSide(0U);
			ApplicationSide(1U);
			Outputs();
			if (Finished()) {
				outcome.finishMs = now;
				break;
			}

			if (now >= hardStopMs) {
				outcome.timedOut = true;
				break;
			}

			AdvanceClock();
		}

		for (uint32 index = 0U; index < 2U; index++) {
			outcome.state[index] = connections[index].State();
			outcome.error[index] = connections[index].Status().error;
		}

		return outcome;
	}


private:
	// Sends a frame from side fromSide. The link draws its faults in a fixed order for every frame, so the same seed gives the same run.
	void Transmit(uint32 fromSide, const TcpSegment& header, std::span<const uint8> data) {
		bool lost = faults.Chance(mix.lossPermille);
		bool delayed = faults.Chance(mix.delayPermille);
		bool duplicated = faults.Chance(mix.duplicatePermille);
		uint32 delayExtra = delayed ? faults.Between(1U, delayExtraMaxMs) : 0U;
		if (lost) {
			outcome.lost++;
			return;
		}

		if (delayed) {
			outcome.delayed++;
		}

		Frame frame;
		frame.header = header;
		frame.data.assign(data.begin(), data.end());
		frame.arrivalMs = now + linkDelayMs + delayExtra;
		frame.toSide = 1U - fromSide;
		frames.push_back(frame);
		if (duplicated) {
			outcome.duplicated++;
			frames.push_back(frame);
		}
	}


	// Delivers every frame whose arrival time has come, earliest first. The frames of one time keep the order they were sent in.
	void DeliverArrivals() {
		while (true) {
			std::size_t chosen = frames.size();
			for (std::size_t index = 0U; index < frames.size(); index++) {
				if (frames[index].arrivalMs <= now && (chosen == frames.size() || frames[index].arrivalMs < frames[chosen].arrivalMs)) {
					chosen = index;
				}
			}

			if (chosen == frames.size()) {
				return;
			}

			Frame frame = frames[chosen];
			frames.erase(frames.begin() + static_cast<std::ptrdiff_t>(chosen));
			TcpSegment segment = frame.header;
			segment.data = std::span<const uint8>(frame.data);
			TcpSegment reset;
			if (connections[frame.toSide].Arrive(segment, now, reset)) {
				Transmit(frame.toSide, reset, std::span<const uint8>());
			}
		}
	}


	// The application of one side: it reads in a piece of 1 to 700 bytes, checks it against the pattern of the other side, and writes a piece of 1
	// to 1000 bytes of its own pattern while there is some left. When everything is written it closes its send side.
	void ApplicationSide(uint32 index) {
		uint32 peerDirection = 1U - index;
		std::vector<uint8> buffer(reads[index].Between(1U, maximumReadPiece));
		Result<uint32> received = connections[index].Receive(buffer);
		if (received.IsOk()) {
			for (uint32 position = 0U; position < received.Value(); position++) {
				if (buffer[position] != PatternByte(outcome.received[index] + position, peerDirection)) {
					outcome.dataWrong[index] = true;
				}
			}

			outcome.received[index] += received.Value();
		}

		if (shutdownSent[index]) {
			return;
		}

		if (written[index] < pairBytes) {
			uint32 remaining = pairBytes - written[index];
			uint32 wanted = writes[index].Between(1U, maximumWritePiece);
			uint32 size = remaining < wanted ? remaining : wanted;
			std::vector<uint8> bytes(size);
			for (uint32 position = 0U; position < size; position++) {
				bytes[position] = PatternByte(written[index] + position, index);
			}

			Result<uint32> accepted = connections[index].Send(bytes);
			if (accepted.IsOk()) {
				written[index] += accepted.Value();
			}
		}

		if (written[index] == pairBytes) {
			connections[index].ShutdownSend();
			shutdownSent[index] = true;
		}
	}


	// The timers and the output of both sides, in the order of the interface: RunTimers, then NextSegment, CopyData and Sent for each segment
	// that the link takes. The link takes every segment (a lost one is taken and dropped), so Sent is called for each.
	void Outputs() {
		for (uint32 index = 0U; index < 2U; index++) {
			connections[index].RunTimers(now);
			TcpConnection::TcpOutgoing outgoing;
			uint32 count = 0U;
			for (; connections[index].NextSegment(now, outgoing); count++) {
				if (count == stepLimit) {
					outcome.stepLimitHit = true;
					break;
				}

				std::vector<uint8> data(outgoing.dataLength);
				uint32 copied = connections[index].CopyData(outgoing, data);
				if (copied != outgoing.dataLength) {
					outcome.copyShort = true;
				}

				Transmit(index, outgoing.header, data);
				connections[index].Sent(outgoing, now);
			}
		}
	}


	// The run is over when a side has an error, or when both sides are closed or in TIME-WAIT and have each taken all the bytes of the other.
	bool Finished() const {
		if (connections[0].Status().error != ResultStatus::ok || connections[1].Status().error != ResultStatus::ok) {
			return true;
		}

		for (uint32 index = 0U; index < 2U; index++) {
			TcpState state = connections[index].State();
			bool terminal = state == TcpState::closed || state == TcpState::timeWait;
			if (!terminal || outcome.received[index] != pairBytes) {
				return false;
			}
		}

		return true;
	}


	// The next time: one millisecond on, or the arrival of the next frame if that comes first.
	void AdvanceClock() {
		uint32 next = now + 1U;
		for (std::size_t index = 0U; index < frames.size(); index++) {
			if (frames[index].arrivalMs > now && frames[index].arrivalMs < next) {
				next = frames[index].arrivalMs;
			}
		}

		now = next;
	}
};


// The result of one run is printed when a check of it fails, with its seed and mix, so the run can be repeated.
void CheckRun(uint32 seed, uint32 mixIndex, const Outcome& run, const FaultMix& mix) {
	bool bounded = !run.timedOut && !run.stepLimitHit && !run.copyShort;
	bool dataIdentical = run.received[0] == pairBytes && run.received[1] == pairBytes && !run.dataWrong[0] && !run.dataWrong[1];
	bool statesOk = (run.state[0] == TcpState::closed || run.state[0] == TcpState::timeWait) && (run.state[1] == TcpState::closed || run.state[1] == TcpState::timeWait);
	bool errorsOk = run.error[0] == ResultStatus::ok && run.error[1] == ResultStatus::ok;
	bool faultsFired = (mix.lossPermille == 0U || run.lost > 0U) && (mix.delayPermille == 0U || run.delayed > 0U) && (mix.duplicatePermille == 0U || run.duplicated > 0U);
	bool faultsAbsent = mix.lossPermille != 0U || mix.delayPermille != 0U || mix.duplicatePermille != 0U || (run.lost == 0U && run.delayed == 0U && run.duplicated == 0U);
	bool inTime = run.finishMs < timeBoundMs;
	if (!bounded || !dataIdentical || !statesOk || !errorsOk || !faultsFired || !faultsAbsent || !inTime) {
		std::printf("run seed %u mix %u: bounded %d data %d states %d errors %d faults %d absent %d time %u ms (lost %u delayed %u duplicated %u)\n", static_cast<unsigned int>(seed), static_cast<unsigned int>(mixIndex), bounded ? 1 : 0, dataIdentical ? 1 : 0, statesOk ? 1 : 0, errorsOk ? 1 : 0, faultsFired ? 1 : 0, faultsAbsent ? 1 : 0,
				static_cast<unsigned int>(run.finishMs), static_cast<unsigned int>(run.lost), static_cast<unsigned int>(run.delayed), static_cast<unsigned int>(run.duplicated));
	}

	VHAL_CHECK(bounded);
	VHAL_CHECK(dataIdentical);
	VHAL_CHECK(statesOk);
	VHAL_CHECK(errorsOk);
	VHAL_CHECK(faultsFired);
	VHAL_CHECK(faultsAbsent);
	VHAL_CHECK(inTime);
}


// Eight seeds, each with the four mixes: no fault, loss 5 %, delay 5 %, and loss, duplicate and delay at 5 % each. Each run is checked on its own.
void EightSeedsOfFourMixesTransferBothWays() {
	const FaultMix mixes[4] = {
		FaultMix{ 0U, 0U, 0U },
		FaultMix{ 50U, 0U, 0U },
		FaultMix{ 0U, 50U, 0U },
		FaultMix{ 50U, 50U, 50U },
	};
	uint32 slowest = 0U;
	for (uint32 seed = 1U; seed <= 8U; seed++) {
		for (uint32 mixIndex = 0U; mixIndex < 4U; mixIndex++) {
			Simulation simulation(seed, mixes[mixIndex]);
			Outcome run = simulation.Run();
			CheckRun(seed, mixIndex, run, mixes[mixIndex]);
			if (run.finishMs > slowest) {
				slowest = run.finishMs;
			}
		}
	}

	std::printf("TestTcpConnectionPair: the slowest of the 32 runs finished at %u ms of simulated time (bound %u ms)\n", static_cast<unsigned int>(slowest), static_cast<unsigned int>(timeBoundMs));
}


}


int main() {
	EightSeedsOfFourMixesTransferBothWays();
	return VhalCheck::Finish("TestTcpConnectionPair");
}
