#include <VHAL.h>
#include <Protocols/USB/Class/Common/BufferedBulkChannel.h>
#include <array>
#include <cstddef>
#include <cstdio>
#include <deque>
#include <span>

// The buffered bulk channel copies its rings in runs: ProduceIn() peeks the TX ring for each IN packet, and StoreOut() pushes each
// OUT packet into the RX ring. Both copies can wrap the end of a ring. The sweep starts each ring at every position, so a transfer
// straddles the wrap at each place it can. The random part runs the channel against a deque with a fixed seed. The bytes that come
// out must be those that went in, in the same order.


namespace {


int failureCount = 0;


void ExpectEqual(long long actual, long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestBulkChannelRuns.cpp:%d: %s is %lld, expected %lld\n", line, expression, actual, expected);
	}
}


#define BR_EQ(actual, expected) ExpectEqual(static_cast<long long>(actual), static_cast<long long>(expected), #actual, __LINE__)


constexpr uint16 txSize = 256;
constexpr uint16 rxSize = 256;
constexpr uint8 packetsPerTransfer = 2;

using Channel = BufferedBulkChannel<txSize, rxSize, packetsPerTransfer>;


uint8 PatternByte(uint32 seed, uint32 index) {
	return static_cast<uint8>((seed * 131U + index * 29U + 7U) & 0xFFU);
}


// Writes the bytes into the TX ring and mirrors what it took in pending, so a later ProduceIn can be checked against it.
void WriteTx(Channel& channel, std::deque<uint8>& pending, uint32 seed, uint16 length) {
	std::array<uint8, txSize> data{};
	for (uint16 index = 0; index < length; index++) {
		data[index] = PatternByte(seed, index);
	}

	const uint16 written = channel.Write(std::span<const uint8>(data.data(), length));
	for (uint16 index = 0; index < written; index++) {
		pending.push_back(data[index]);
	}
}


// Produces one IN stage of up to the transfer size and checks its bytes against the pending bytes that are not yet marked. Returns
// the count of the stage, which the caller commits later.
uint16 ProduceAndCheck(Channel& channel, const std::deque<uint8>& pending, uint16 marked) {
	std::array<uint8, Channel::TransferSize> stage{};
	stage.fill(0xCCU);
	const size_t available = pending.size() - marked;
	const size_t expectedCount = available < Channel::TransferSize ? available : Channel::TransferSize;
	const size_t produced = channel.ProduceIn(std::span<uint8>(stage));
	BR_EQ(produced, expectedCount);
	for (size_t index = 0; index < produced; index++) {
		BR_EQ(stage[index], pending[marked + index]);
	}
	return static_cast<uint16>(produced);
}


// Stores one OUT packet, when the RX ring has room for one, and mirrors it in pending.
void StoreOutPacket(Channel& channel, std::deque<uint8>& pending, uint32 seed, uint16 length) {
	std::array<uint8, 64> packet{};
	for (uint16 index = 0; index < length; index++) {
		packet[index] = PatternByte(seed, index);
	}

	if (!channel.CanAcceptOut()) {
		return;
	}

	channel.StoreOut(std::span<const uint8>(packet.data(), length));
	for (uint16 index = 0; index < length; index++) {
		pending.push_back(packet[index]);
	}
}


// Reads up to length bytes from the RX ring and checks them against the front of pending.
void ReadAndCheck(Channel& channel, std::deque<uint8>& pending, uint16 length) {
	std::array<uint8, txSize> out{};
	out.fill(0xDDU);
	const size_t read = channel.Read(std::span<uint8>(out.data(), length));
	const size_t expectedRead = pending.size() < length ? pending.size() : length;
	BR_EQ(read, expectedRead);
	for (size_t index = 0; index < read; index++) {
		BR_EQ(out[index], pending.front());
		pending.pop_front();
	}
	for (size_t index = read; index < length; index++) {
		BR_EQ(out[index], 0xDDU);
	}
}


// For every start position of the TX and RX rings: fill the TX ring so that a stage straddles its end, produce two stages, commit
// them one at a time, and check the bytes of each. Then store OUT packets that straddle the end of the RX ring and read them back.
void TestEveryWrapPosition() {
	for (uint16 lead = 0; lead < txSize; lead++) {
		Channel channel;
		std::deque<uint8> txPending;
		std::deque<uint8> rxPending;

		// Move the TX read position to lead: write lead bytes and send them all, so the ring holds nothing and starts at lead.
		WriteTx(channel, txPending, lead, lead);
		while (!txPending.empty()) {
			const uint16 produced = ProduceAndCheck(channel, txPending, 0);
			channel.CommitIn(produced);
			txPending.erase(txPending.begin(), txPending.begin() + produced);
		}

		// Two stages of the transfer size cross the wrap. The second one is produced while the first is in flight, and the first is
		// committed before the second, so the commit of a count that is not every mark runs too.
		WriteTx(channel, txPending, lead + 3U, 200);
		const uint16 first = ProduceAndCheck(channel, txPending, 0);
		const uint16 second = ProduceAndCheck(channel, txPending, first);
		channel.CommitIn(first);
		txPending.erase(txPending.begin(), txPending.begin() + first);
		channel.CommitIn(second);
		txPending.erase(txPending.begin(), txPending.begin() + second);
		BR_EQ(channel.GetWritableCount() + txPending.size(), txSize);

		// RX: one OUT packet to set the position, read it, then packets that straddle the end of the ring.
		StoreOutPacket(channel, rxPending, lead, static_cast<uint16>(lead % 64U));
		ReadAndCheck(channel, rxPending, static_cast<uint16>(lead % 64U));
		for (uint32 round = 0; round < 6; round++) {
			StoreOutPacket(channel, rxPending, lead + round, 64);
		}
		ReadAndCheck(channel, rxPending, static_cast<uint16>(txSize));
		BR_EQ(rxPending.size(), 0);
	}
}


// A random sequence of TX writes, stage produces, commits and RX packets and reads, against deques with the same bytes.
void TestRandomAgainstModel() {
	Channel channel;
	std::deque<uint8> txPending;
	std::deque<uint8> rxPending;
	std::deque<uint16> stages;
	uint32 state = 0x2545F491U;

	for (uint32 round = 0; round < 4000; round++) {
		state = state * 1103515245U + 12345U;
		const uint32 action = (state >> 16) % 4U;
		state = state * 1103515245U + 12345U;
		const uint16 length = static_cast<uint16>((state >> 16) % 100U);

		uint16 marked = 0;
		for (uint16 stage : stages) {
			marked = static_cast<uint16>(marked + stage);
		}

		if (action == 0) {
			WriteTx(channel, txPending, round, length);
		} else if (action == 1) {
			if (stages.size() < 2) {
				const uint16 produced = ProduceAndCheck(channel, txPending, marked);
				if (produced > 0) {
					stages.push_back(produced);
				}
			}
		} else if (action == 2) {
			if (!stages.empty()) {
				const uint16 committed = stages.front();
				stages.pop_front();
				channel.CommitIn(committed);
				txPending.erase(txPending.begin(), txPending.begin() + committed);
			}
		} else {
			StoreOutPacket(channel, rxPending, round, static_cast<uint16>(length % 65U));
			ReadAndCheck(channel, rxPending, length);
		}

		BR_EQ(channel.GetReadableCount(), rxPending.size());
	}
}


}


int main() {
	TestEveryWrapPosition();
	TestRandomAgainstModel();

	if (failureCount == 0) {
		std::printf("TestBulkChannelRuns: all checks passed\n");
		return 0;
	}

	std::printf("TestBulkChannelRuns: %d check(s) failed\n", failureCount);
	return 1;
}
