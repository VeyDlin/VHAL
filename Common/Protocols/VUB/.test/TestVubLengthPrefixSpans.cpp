#include "SimCheck.h"
#include <Protocols/VUB/Framing/LengthPrefix.h>
#include <Protocols/VUB/Meta.h>
#include <array>
#include <cstddef>
#include <span>
#include <vector>


// The span form of LengthPrefix::Push must give the packets and the refusals of the byte form, for any split of the stream. Each case
// feeds one wire stream two ways: byte by byte through Push(byte), and in random splits through Push(span). The events of a run are
// the packets, with their length and payload, and the refusals. The two lists of events must be equal, and the seeds are fixed, so a
// failure can be run again.


namespace {


std::size_t packetTotal = 0;
std::size_t refusalTotal = 0;


// A xorshift generator. Its state is never zero, so a seed of zero is made one.
class Random {
public:
	explicit Random(uint32 seed)
		: state(seed == 0U ? 0x9E3779B9U : seed) {
	}


	uint32 Next() {
		state ^= state << 13;
		state ^= state >> 17;
		state ^= state << 5;
		return state;
	}


	// A number from 0 to bound - 1.
	std::size_t Below(std::size_t bound) {
		return static_cast<std::size_t>(Next() % static_cast<uint32>(bound));
	}


private:
	uint32 state;
};


// One thing the framing reported: a packet with its length and payload, or a refusal of a header.
struct Event {
	VUB::FrameStatus status = VUB::FrameStatus::pending;
	std::size_t length = 0;
	std::vector<uint8> payload;
};


// The largest payload a header of the width can name, and the largest frame the generator makes.
template<std::size_t Width>
constexpr std::size_t MaxLength() {
	return Width == 1 ? 255 : 600;
}


// A frame with a good header of the given length. The check makes the sum of the sync, the length bytes and the check 00.
template<std::size_t Width>
std::vector<uint8> EncodeFrame(std::size_t length, Random& random) {
	std::vector<uint8> frame;
	frame.push_back(0xA5);
	uint32 sum = 0xA5U;
	for (std::size_t index = 0; index < Width; index++) {
		uint8 part = static_cast<uint8>((length >> (8 * index)) & 0xFFU);
		frame.push_back(part);
		sum += part;
	}

	frame.push_back(static_cast<uint8>(0U - sum));
	for (std::size_t index = 0; index < length; index++) {
		frame.push_back(static_cast<uint8>(random.Next()));
	}

	return frame;
}


// Appends one piece of a stream. The pieces are valid frames, frames with a damaged header, frames whose length is over the receive
// buffer, a frame that lost a payload byte, garbage, and stray sync bytes.
template<std::size_t Width>
void AppendPiece(std::vector<uint8>& wire, Random& random, std::size_t limit) {
	std::size_t kind = random.Below(12);
	if (kind < 5) {
		std::size_t length = 1 + random.Below(limit);
		std::vector<uint8> frame = EncodeFrame<Width>(length, random);
		wire.insert(wire.end(), frame.begin(), frame.end());
	} else if (kind < 7) {
		std::size_t length = limit + 1 + random.Below(MaxLength<Width>() - limit);
		std::vector<uint8> frame = EncodeFrame<Width>(length, random);
		wire.insert(wire.end(), frame.begin(), frame.end());
	} else if (kind < 9) {
		std::size_t length = 1 + random.Below(limit);
		std::vector<uint8> frame = EncodeFrame<Width>(length, random);
		std::size_t header = random.Below(Width + 2);
		uint8 flip = static_cast<uint8>(1 + random.Below(255));
		frame[header] = static_cast<uint8>(frame[header] ^ flip);
		wire.insert(wire.end(), frame.begin(), frame.end());
	} else if (kind == 9) {
		std::size_t length = 2 + random.Below(limit - 1);
		std::vector<uint8> frame = EncodeFrame<Width>(length, random);
		std::size_t lost = Width + 2 + random.Below(length);
		frame.erase(frame.begin() + static_cast<std::ptrdiff_t>(lost));
		wire.insert(wire.end(), frame.begin(), frame.end());
	} else if (kind == 10) {
		std::size_t count = 1 + random.Below(8);
		for (std::size_t index = 0; index < count; index++) {
			wire.push_back(static_cast<uint8>(random.Next()));
		}
	} else {
		std::size_t count = 1 + random.Below(3);
		for (std::size_t index = 0; index < count; index++) {
			wire.push_back(0xA5);
		}
	}
}


template<std::size_t Width>
std::vector<uint8> MakeWire(Random& random, std::size_t limit, std::size_t size) {
	std::vector<uint8> wire;
	while (wire.size() < size) {
		AppendPiece<Width>(wire, random, limit);
	}

	return wire;
}


// The event of a status that the caller takes: a packet carries its payload, copied from out.
Event MakeEvent(VUB::FrameStatus status, std::size_t length, std::span<const uint8> out) {
	Event event;
	event.status = status;
	event.length = length;
	if (status == VUB::FrameStatus::packet) {
		event.payload.assign(out.begin(), out.begin() + static_cast<std::ptrdiff_t>(length));
	}

	return event;
}


bool SameEvents(const std::vector<Event>& first, const std::vector<Event>& second) {
	if (first.size() != second.size()) {
		return false;
	}

	for (std::size_t index = 0; index < first.size(); index++) {
		if (first[index].status != second[index].status || first[index].length != second[index].length
			|| first[index].payload != second[index].payload) {
			return false;
		}
	}

	return true;
}


// The events of the stream fed one byte at a time.
template<typename Framing>
std::vector<Event> RunBytes(const std::vector<uint8>& wire, std::span<uint8> out) {
	Framing framing;
	std::vector<Event> events;
	for (uint8 byte : wire) {
		std::size_t length = 0;
		VUB::FrameStatus status = framing.Push(byte, out, length);
		if (status != VUB::FrameStatus::pending) {
			events.push_back(MakeEvent(status, length, out));
		}
	}

	return events;
}


// The events of the stream fed in random splits through the span form. Each call gives the framing the rest of the split, and the
// framing takes it up to the byte that ends a packet or refuses a header.
template<typename Framing>
std::vector<Event> RunSpans(const std::vector<uint8>& wire, std::span<uint8> out, Random& random) {
	Framing framing;
	std::vector<Event> events;
	std::size_t position = 0;
	while (position < wire.size()) {
		std::size_t chunk = 1 + random.Below(40);
		if (chunk > wire.size() - position) {
			chunk = wire.size() - position;
		}

		std::span<const uint8> bytes(wire.data() + position, chunk);
		while (!bytes.empty()) {
			std::size_t length = 0;
			VUB::FrameStatus status = VUB::FrameStatus::pending;
			std::size_t taken = framing.Push(bytes, out, length, status);
			SIM_EXPECT(taken > 0);
			if (status != VUB::FrameStatus::pending) {
				events.push_back(MakeEvent(status, length, out));
			}

			bytes = bytes.subspan(taken);
		}

		position += chunk;
	}

	return events;
}


// One stream, both ways. The counts of packets and refusals are added to the totals, so main can see the cases were reached.
template<std::size_t Width>
void CheckSeed(uint32 seed, std::size_t limit) {
	Random random(seed);
	std::vector<uint8> wire = MakeWire<Width>(random, limit, 1500);
	std::array<uint8, 300> buffer{};
	std::span<uint8> out(buffer.data(), limit);

	std::vector<Event> bytewise = RunBytes<VUB::LengthPrefix<Width>>(wire, out);
	std::vector<Event> spanwise = RunSpans<VUB::LengthPrefix<Width>>(wire, out, random);
	SIM_EXPECT(SameEvents(bytewise, spanwise));

	for (const Event& event : bytewise) {
		if (event.status == VUB::FrameStatus::packet) {
			packetTotal++;
		} else if (event.status == VUB::FrameStatus::tooLong) {
			refusalTotal++;
		}
	}
}


// Many seeds, for each width, for a short receive buffer and a long one.
void CheckSeeds() {
	for (uint32 seed = 1; seed <= 300; seed++) {
		CheckSeed<1>(seed, 16);
		CheckSeed<1>(seed, 64);
		CheckSeed<2>(seed, 16);
		CheckSeed<2>(seed, 300);
	}
}


// A valid frame that is split at every byte: each split gives the same packet, with its length and payload.
void CheckEverySplit() {
	const std::vector<uint8> frame = {0xA5, 0x03, 0x58, 0x11, 0x22, 0x33};
	for (std::size_t split = 1; split < frame.size(); split++) {
		VUB::LengthPrefix<1> framing;
		std::array<uint8, 16> buffer{};
		std::span<uint8> out(buffer.data(), buffer.size());
		std::span<const uint8> first(frame.data(), split);
		std::span<const uint8> second(frame.data() + split, frame.size() - split);

		std::size_t length = 0;
		VUB::FrameStatus status = VUB::FrameStatus::pending;
		std::size_t taken = framing.Push(first, out, length, status);
		SIM_EXPECT(taken == first.size());
		SIM_EXPECT(status == VUB::FrameStatus::pending);

		taken = framing.Push(second, out, length, status);
		SIM_EXPECT(taken == second.size());
		SIM_EXPECT(status == VUB::FrameStatus::packet);
		SIM_EXPECT(length == 3);
		SIM_EXPECT(buffer[0] == 0x11);
		SIM_EXPECT(buffer[2] == 0x33);
	}
}


// A packet ends in the middle of a span: the span returns at the last byte of the packet, and the bytes after it are left to the caller.
void CheckSpanStopsAtPacketEnd() {
	VUB::LengthPrefix<1> framing;
	std::array<uint8, 16> buffer{};
	std::span<uint8> out(buffer.data(), buffer.size());
	const std::vector<uint8> wire = {0xA5, 0x03, 0x58, 0x11, 0x22, 0x33, 0xA5, 0x01, 0x5A, 0x44};
	std::size_t length = 0;
	VUB::FrameStatus status = VUB::FrameStatus::pending;
	std::size_t taken = framing.Push(std::span<const uint8>(wire), out, length, status);
	SIM_EXPECT(status == VUB::FrameStatus::packet);
	SIM_EXPECT(taken == 6);
	SIM_EXPECT(length == 3);
}


}


int main() {
	CheckEverySplit();
	CheckSpanStopsAtPacketEnd();
	CheckSeeds();
	SIM_EXPECT(packetTotal > 0);
	SIM_EXPECT(refusalTotal > 0);
	return SimFinish("TestVubLengthPrefixSpans");
}
