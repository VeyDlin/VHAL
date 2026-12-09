#include "SimCheck.h"
#include "Chains.h"
#include <Protocols/VUB/Builder.h>
#include <Protocols/VUB/Framing/LengthPrefix.h>
#include <Protocols/VUB/Receiver.h>
#include <Protocols/VUB/Stack.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>
#include <vector>


// A whole stack, fed two ways over the same wire and the same chunks. The byte path calls Feed once per byte. The span path gives each
// chunk to the receiver of the link, which is what an interrupt does with a run of bytes, so the bytes go into the receive ring as one
// run. Each chunk is followed by Process. The packets and the drop counts of the two stacks must be equal. Every fifth chunk is a burst
// longer than the receive ring, so the ring-full drops are compared too.


namespace {


// The receiver the span link was given. The test reads it after the stack is built, and runs the stack before it is built again.
inline VUB::Receiver spanReceiver;


// A byte-stream link that receives in an interrupt. The test plays the interrupt through spanReceiver.
struct SpanStreamLink {
	static constexpr VUB::LinkTraits traits = VUB::LinkTraits().MaxPacket(64).HalfDuplex().Starts(VUB::Initiator::Either);


	void SetReceiver(VUB::Receiver value) {
		spanReceiver = value;
	}


	Result<std::size_t> Write(std::span<const uint8> bytes) {
		return bytes.size();
	}
};


using SpanStack = VUB::Stack<+[] {
	return VUB::Builder()
		.CountDrops()
		.Framing<VUB::LengthPrefix<1>>()
		.Link<SpanStreamLink>()
		.MaxPayload(40)
		.ReceiveRing(256)
		.OnReceive<&TestReceive>()
		.Clock<&TestClock>();
}>;


// What a run of the stack gave out: the packets in order, and the counts of the drops the receive side made.
struct Outcome {
	std::vector<std::vector<uint8>> packets;
	std::size_t ringFull = 0;
	std::size_t tooLong = 0;
	std::size_t framingError = 0;
};


// Appends one piece of the wire: a valid frame, a frame over the packet size, a frame with a damaged header, or garbage.
void AppendPiece(std::vector<uint8>& wire, uint32& state) {
	state ^= state << 13;
	state ^= state >> 17;
	state ^= state << 5;
	std::size_t kind = state % 10;
	std::size_t length = 1 + (state >> 8) % 40;
	if (kind < 5) {
		wire.push_back(0xA5);
		wire.push_back(static_cast<uint8>(length));
		wire.push_back(static_cast<uint8>(0U - (0xA5U + length)));
		for (std::size_t index = 0; index < length; index++) {
			wire.push_back(static_cast<uint8>(index * 7 + length));
		}
	} else if (kind < 7) {
		std::size_t over = 41 + (state >> 8) % 200;
		wire.push_back(0xA5);
		wire.push_back(static_cast<uint8>(over));
		wire.push_back(static_cast<uint8>(0U - (0xA5U + over)));
		for (std::size_t index = 0; index < over; index++) {
			wire.push_back(static_cast<uint8>(index * 3 + 1));
		}
	} else if (kind < 9) {
		wire.push_back(0xA5);
		wire.push_back(static_cast<uint8>(length));
		wire.push_back(static_cast<uint8>(state >> 16));
		for (std::size_t index = 0; index < length; index++) {
			wire.push_back(static_cast<uint8>(index));
		}
	} else {
		std::size_t count = 1 + (state >> 8) % 6;
		for (std::size_t index = 0; index < count; index++) {
			wire.push_back(static_cast<uint8>(state >> (index * 4)));
		}
	}
}


// The chunk sizes of a wire: a random size from 1 to 70, and every fifth chunk a burst of 300 bytes, cut to what is left.
std::vector<std::size_t> MakeChunks(std::size_t size, uint32& state) {
	std::vector<std::size_t> chunks;
	std::size_t total = 0;
	std::size_t number = 0;
	while (total < size) {
		state ^= state << 13;
		state ^= state >> 17;
		state ^= state << 5;
		std::size_t chunk = number % 5 == 4 ? 300 : 1 + state % 70;
		if (chunk > size - total) {
			chunk = size - total;
		}

		chunks.push_back(chunk);
		total += chunk;
		number++;
	}

	return chunks;
}


// Collects what the stack received and dropped.
Outcome Collect(SpanStack& stack) {
	Outcome outcome;
	std::size_t count = testReceivedCount < 256 ? testReceivedCount : 256;
	for (std::size_t index = 0; index < count; index++) {
		outcome.packets.emplace_back(testReceived[index].begin(), testReceived[index].begin() + static_cast<std::ptrdiff_t>(testReceivedLength[index]));
	}

	VUB::DropReport report = stack.Drops();
	outcome.ringFull = report.ringFull;
	outcome.tooLong = report.tooLong;
	outcome.framingError = report.framingError;
	return outcome;
}


// The stack fed one byte at a time through Feed.
Outcome RunByteWise(const std::vector<uint8>& wire, const std::vector<std::size_t>& chunks) {
	testReceivedCount = 0;
	testNowUs = 0;
	SpanStreamLink link;
	SpanStack stack(link);
	std::size_t position = 0;
	for (std::size_t chunk : chunks) {
		for (std::size_t index = 0; index < chunk; index++) {
			stack.Feed(wire[position]);
			position++;
		}

		stack.Process();
	}

	return Collect(stack);
}


// The stack fed one run of bytes per chunk through the receiver of its link.
Outcome RunSpans(const std::vector<uint8>& wire, const std::vector<std::size_t>& chunks) {
	testReceivedCount = 0;
	testNowUs = 0;
	SpanStreamLink link;
	SpanStack stack(link);
	SIM_EXPECT(spanReceiver.Attached());
	std::size_t position = 0;
	for (std::size_t chunk : chunks) {
		spanReceiver.Feed(std::span<const uint8>(wire.data() + position, chunk));
		position += chunk;
		stack.Process();
	}

	return Collect(stack);
}


void CheckSeed(uint32 seed, std::size_t& packetCount) {
	uint32 state = seed * 2654435761U + 1U;
	std::vector<uint8> wire;
	while (wire.size() < 900) {
		AppendPiece(wire, state);
	}

	std::vector<std::size_t> chunks = MakeChunks(wire.size(), state);
	Outcome bytewise = RunByteWise(wire, chunks);
	Outcome spanwise = RunSpans(wire, chunks);

	SIM_EXPECT(bytewise.packets == spanwise.packets);
	SIM_EXPECT(bytewise.ringFull == spanwise.ringFull);
	SIM_EXPECT(bytewise.tooLong == spanwise.tooLong);
	SIM_EXPECT(bytewise.framingError == spanwise.framingError);
	packetCount += bytewise.packets.size();
}


}


int main() {
	std::size_t packetCount = 0;
	for (uint32 seed = 1; seed <= 40; seed++) {
		CheckSeed(seed, packetCount);
	}

	SIM_EXPECT(packetCount > 0);
	return SimFinish("TestVubReceiveSpans");
}
