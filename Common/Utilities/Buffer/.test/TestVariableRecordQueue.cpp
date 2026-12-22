#include <VHAL.h>
#include <VhalCheck.h>
#include <Utilities/Buffer/VariableRecordQueue.h>
#include <Utilities/Memory/Storage.h>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <random>
#include <span>
#include <vector>

// Host tests of VariableRecordQueue: the order of the records, the refusals (busy, messageTooLong, notReady, empty), a record of no data,
// an exact fit, the longest data, headers of odd and of 6 bytes, a Front span that stays valid until Pop or Clear, Memory::External with its span
// and with a span that is too short, Clear, a static queue, and a seeded model against a deque.


namespace {


// A header of odd size: three bytes, with no padding.
struct ThreeByteHeader {
	uint8 first = 0;
	uint8 second = 0;
	uint8 third = 0;

	constexpr bool operator==(const ThreeByteHeader& other) const = default;
};


// A header of the size of an Endpoint: an address of four bytes and a port of two, with no padding.
struct SixByteHeader {
	uint8 address[4] = {};
	uint16 port = 0;

	constexpr bool operator==(const SixByteHeader& other) const = default;
};


static_assert(sizeof(ThreeByteHeader) == 3, "the odd header is three bytes");
static_assert(sizeof(SixByteHeader) == 6, "the port header is six bytes, as an Endpoint is");
static_assert(VariableRecordQueue<ThreeByteHeader, 32>::recordOverhead == 5, "a record of a three-byte header has 5 bytes before its data");
static_assert(VariableRecordQueue<SixByteHeader, 32>::recordOverhead == 8, "a record of a six-byte header has 8 bytes before its data");


std::vector<uint8> Pattern(std::size_t length, uint8 seed) {
	std::vector<uint8> bytes(length);
	for (std::size_t index = 0; index < length; index++) {
		bytes[index] = static_cast<uint8>(seed + index * 7U);
	}

	return bytes;
}


bool SameBytes(std::span<const uint8> actual, const std::vector<uint8>& expected) {
	if (actual.size() != expected.size()) {
		return false;
	}

	for (std::size_t index = 0; index < expected.size(); index++) {
		if (actual[index] != expected[index]) {
			return false;
		}
	}

	return true;
}


void TestOrder() {
	VariableRecordQueue<ThreeByteHeader, 64> queue;
	VHAL_CHECK(queue.Ready());
	VHAL_CHECK(queue.Empty());

	ThreeByteHeader header;
	std::span<const uint8> data;
	VHAL_CHECK_EQ(queue.Front(header, data), ResultStatus::empty);

	const ThreeByteHeader firstHeader{0x11, 0x12, 0x13};
	const ThreeByteHeader secondHeader{0x21, 0x22, 0x23};
	const ThreeByteHeader thirdHeader{0x31, 0x32, 0x33};
	const std::vector<uint8> firstData = {1, 2, 3};
	const std::vector<uint8> thirdData = {4, 5, 6, 7, 8};
	VHAL_CHECK_EQ(queue.Push(firstHeader, std::span<const uint8>(firstData)), ResultStatus::ok);
	VHAL_CHECK_EQ(queue.Push(secondHeader, std::span<const uint8>()), ResultStatus::ok);
	VHAL_CHECK_EQ(queue.Push(thirdHeader, std::span<const uint8>(thirdData)), ResultStatus::ok);
	VHAL_CHECK(!queue.Empty());

	VHAL_CHECK_EQ(queue.Front(header, data), ResultStatus::ok);
	VHAL_CHECK(header == firstHeader);
	VHAL_CHECK(SameBytes(data, firstData));
	queue.Pop();

	VHAL_CHECK_EQ(queue.Front(header, data), ResultStatus::ok);
	VHAL_CHECK(header == secondHeader);
	VHAL_CHECK_EQ(data.size(), static_cast<std::size_t>(0));
	queue.Pop();

	VHAL_CHECK_EQ(queue.Front(header, data), ResultStatus::ok);
	VHAL_CHECK(header == thirdHeader);
	VHAL_CHECK(SameBytes(data, thirdData));
	queue.Pop();

	VHAL_CHECK(queue.Empty());
	VHAL_CHECK_EQ(queue.Front(header, data), ResultStatus::empty);
	queue.Pop();
	VHAL_CHECK(queue.Empty());
}


void TestFullQueueRefusesAndKeepsTheOthers() {
	// Each record of 5 data bytes takes 10 bytes, so two of them fill a budget of 20.
	VariableRecordQueue<ThreeByteHeader, 20> queue;
	const std::vector<uint8> five = Pattern(5, 0x40);
	const std::vector<uint8> one = {0x99};
	const ThreeByteHeader firstHeader{1, 1, 1};
	const ThreeByteHeader secondHeader{2, 2, 2};
	const ThreeByteHeader refusedHeader{3, 3, 3};

	VHAL_CHECK_EQ(queue.Push(firstHeader, std::span<const uint8>(five)), ResultStatus::ok);
	VHAL_CHECK_EQ(queue.Push(secondHeader, std::span<const uint8>(five)), ResultStatus::ok);
	VHAL_CHECK_EQ(queue.Push(refusedHeader, std::span<const uint8>(one)), ResultStatus::busy);
	VHAL_CHECK_EQ(queue.Push(refusedHeader, std::span<const uint8>()), ResultStatus::busy);

	ThreeByteHeader header;
	std::span<const uint8> data;
	VHAL_CHECK_EQ(queue.Front(header, data), ResultStatus::ok);
	VHAL_CHECK(header == firstHeader);
	VHAL_CHECK(SameBytes(data, five));
	queue.Pop();

	VHAL_CHECK_EQ(queue.Front(header, data), ResultStatus::ok);
	VHAL_CHECK(header == secondHeader);
	VHAL_CHECK(SameBytes(data, five));
	queue.Pop();
	VHAL_CHECK(queue.Empty());

	// A refused record leaves nothing behind: the budget is whole again.
	VHAL_CHECK_EQ(queue.Push(refusedHeader, std::span<const uint8>(five)), ResultStatus::ok);
	VHAL_CHECK_EQ(queue.Front(header, data), ResultStatus::ok);
	VHAL_CHECK(header == refusedHeader);
	VHAL_CHECK(SameBytes(data, five));

	// A record bigger than the whole budget is busy too, not messageTooLong.
	const std::vector<uint8> sixteen = Pattern(16, 0x10);
	VariableRecordQueue<ThreeByteHeader, 20> small;
	VHAL_CHECK_EQ(small.Push(refusedHeader, std::span<const uint8>(sixteen)), ResultStatus::busy);
	VHAL_CHECK(small.Empty());
}


void TestEmptyRecord() {
	// The budget holds exactly one record of no data: 5 bytes of header.
	VariableRecordQueue<ThreeByteHeader, 5> queue;
	const ThreeByteHeader header{7, 8, 9};
	const std::vector<uint8> one = {0x42};

	VHAL_CHECK_EQ(queue.Push(header, std::span<const uint8>()), ResultStatus::ok);
	VHAL_CHECK_EQ(queue.Push(header, std::span<const uint8>(one)), ResultStatus::busy);

	ThreeByteHeader readHeader;
	std::span<const uint8> data = std::span<const uint8>(one);
	VHAL_CHECK_EQ(queue.Front(readHeader, data), ResultStatus::ok);
	VHAL_CHECK(readHeader == header);
	VHAL_CHECK(data.empty());
	queue.Pop();
	VHAL_CHECK(queue.Empty());

	VHAL_CHECK_EQ(queue.Push(header, std::span<const uint8>()), ResultStatus::ok);
	VHAL_CHECK_EQ(queue.Front(readHeader, data), ResultStatus::ok);
	VHAL_CHECK(readHeader == header);
	VHAL_CHECK_EQ(data.size(), static_cast<std::size_t>(0));
}


void TestExactFit() {
	// 5 bytes of header and 4 of data fill a budget of 9 exactly.
	VariableRecordQueue<ThreeByteHeader, 9> queue;
	const ThreeByteHeader header{4, 4, 4};
	const std::vector<uint8> four = Pattern(4, 0x30);

	VHAL_CHECK_EQ(queue.Push(header, std::span<const uint8>(four)), ResultStatus::ok);
	VHAL_CHECK_EQ(queue.Push(header, std::span<const uint8>()), ResultStatus::busy);

	ThreeByteHeader readHeader;
	std::span<const uint8> data;
	VHAL_CHECK_EQ(queue.Front(readHeader, data), ResultStatus::ok);
	VHAL_CHECK(readHeader == header);
	VHAL_CHECK(SameBytes(data, four));
	queue.Pop();
	VHAL_CHECK(queue.Empty());

	VHAL_CHECK_EQ(queue.Push(header, std::span<const uint8>(four)), ResultStatus::ok);
	VHAL_CHECK_EQ(queue.Front(readHeader, data), ResultStatus::ok);
	VHAL_CHECK(SameBytes(data, four));
}


void TestLongestData() {
	// The longest data a 16-bit length holds is 65535 bytes: the budget is that and the 8-byte header of an Endpoint-sized header.
	std::vector<uint8> memory(65535U + 8U);
	VariableRecordQueue<SixByteHeader, 65535U + 8U, Memory::External> queue{std::span<uint8>(memory)};
	VHAL_CHECK(queue.Ready());

	const SixByteHeader header{{10, 0, 0, 1}, 5353};
	const std::vector<uint8> longest = Pattern(65535U, 0x5A);
	VHAL_CHECK_EQ(queue.Push(header, std::span<const uint8>(longest)), ResultStatus::ok);

	SixByteHeader readHeader;
	std::span<const uint8> data;
	VHAL_CHECK_EQ(queue.Front(readHeader, data), ResultStatus::ok);
	VHAL_CHECK(readHeader == header);
	VHAL_CHECK(SameBytes(data, longest));
	queue.Pop();
	VHAL_CHECK(queue.Empty());

	// One byte more is messageTooLong, whatever the budget, and the queue holds nothing.
	const std::vector<uint8> tooLong = Pattern(65536U, 0x5B);
	VHAL_CHECK_EQ(queue.Push(header, std::span<const uint8>(tooLong)), ResultStatus::messageTooLong);
	VHAL_CHECK(queue.Empty());
}


void TestOddHeaderAtAnyAddress() {
	// Records of 6, 7 and 8 bytes start at offsets 0, 6 and 13 of the budget, so the header and the length are read at odd addresses.
	VariableRecordQueue<ThreeByteHeader, 64> queue;
	const std::vector<uint8> one = {0xA1};
	const std::vector<uint8> two = {0xB1, 0xB2};
	const std::vector<uint8> three = {0xC1, 0xC2, 0xC3};
	const ThreeByteHeader firstHeader{0xE1, 0xE2, 0xE3};
	const ThreeByteHeader secondHeader{0xF1, 0xF2, 0xF3};
	const ThreeByteHeader thirdHeader{0x01, 0x02, 0x03};

	VHAL_CHECK_EQ(queue.Push(firstHeader, std::span<const uint8>(one)), ResultStatus::ok);
	VHAL_CHECK_EQ(queue.Push(secondHeader, std::span<const uint8>(two)), ResultStatus::ok);
	VHAL_CHECK_EQ(queue.Push(thirdHeader, std::span<const uint8>(three)), ResultStatus::ok);

	ThreeByteHeader header;
	std::span<const uint8> data;
	VHAL_CHECK_EQ(queue.Front(header, data), ResultStatus::ok);
	VHAL_CHECK(header == firstHeader);
	VHAL_CHECK(SameBytes(data, one));
	queue.Pop();

	VHAL_CHECK_EQ(queue.Front(header, data), ResultStatus::ok);
	VHAL_CHECK(header == secondHeader);
	VHAL_CHECK(SameBytes(data, two));
	queue.Pop();

	VHAL_CHECK_EQ(queue.Front(header, data), ResultStatus::ok);
	VHAL_CHECK(header == thirdHeader);
	VHAL_CHECK(SameBytes(data, three));
	queue.Pop();
	VHAL_CHECK(queue.Empty());
}


void TestFrontSpanStaysValidUntilPop() {
	VariableRecordQueue<ThreeByteHeader, 64> queue;
	const ThreeByteHeader firstHeader{1, 2, 3};
	const ThreeByteHeader laterHeader{4, 5, 6};
	const std::vector<uint8> first = Pattern(4, 0x70);
	const std::vector<uint8> later = {9, 9, 9};
	VHAL_CHECK_EQ(queue.Push(firstHeader, std::span<const uint8>(first)), ResultStatus::ok);

	ThreeByteHeader header;
	std::span<const uint8> data;
	VHAL_CHECK_EQ(queue.Front(header, data), ResultStatus::ok);

	// Pushes do not move the records in front, so the span still names the bytes of the first record.
	VHAL_CHECK_EQ(queue.Push(laterHeader, std::span<const uint8>(later)), ResultStatus::ok);
	VHAL_CHECK_EQ(queue.Push(laterHeader, std::span<const uint8>()), ResultStatus::ok);
	VHAL_CHECK(SameBytes(data, first));
	VHAL_CHECK(header == firstHeader);

	queue.Pop();
	ThreeByteHeader nextHeader;
	std::span<const uint8> nextData;
	VHAL_CHECK_EQ(queue.Front(nextHeader, nextData), ResultStatus::ok);
	VHAL_CHECK(nextHeader == laterHeader);
	VHAL_CHECK(SameBytes(nextData, later));
}


void TestClearEndsTheFrontSpan() {
	VariableRecordQueue<ThreeByteHeader, 64> queue;
	const ThreeByteHeader firstHeader{1, 2, 3};
	const ThreeByteHeader secondHeader{4, 5, 6};
	const std::vector<uint8> first = {1, 2, 3, 4};
	const std::vector<uint8> second = {9, 9, 9, 9};
	VHAL_CHECK_EQ(queue.Push(firstHeader, std::span<const uint8>(first)), ResultStatus::ok);

	ThreeByteHeader header;
	std::span<const uint8> data;
	VHAL_CHECK_EQ(queue.Front(header, data), ResultStatus::ok);
	VHAL_CHECK(SameBytes(data, first));

	// Clear ends the span as Pop does: the next Push writes at offset 0, over the bytes the span names.
	queue.Clear();
	VHAL_CHECK_EQ(queue.Push(secondHeader, std::span<const uint8>(second)), ResultStatus::ok);
	VHAL_CHECK_EQ(data[0], static_cast<uint8>(9));
	VHAL_CHECK_EQ(data[3], static_cast<uint8>(9));

	VHAL_CHECK_EQ(queue.Front(header, data), ResultStatus::ok);
	VHAL_CHECK(header == secondHeader);
	VHAL_CHECK(SameBytes(data, second));
}


void TestExternalMemory() {
	std::vector<uint8> memory(40U, 0xEE);
	VariableRecordQueue<SixByteHeader, 40U, Memory::External> queue{std::span<uint8>(memory)};
	VHAL_CHECK(queue.Ready());

	const SixByteHeader header{{192, 168, 1, 7}, 1234};
	const std::vector<uint8> thirty = Pattern(32U, 0x21);
	VHAL_CHECK_EQ(queue.Push(header, std::span<const uint8>(thirty)), ResultStatus::ok);
	VHAL_CHECK_EQ(queue.Push(header, std::span<const uint8>()), ResultStatus::busy);

	// The record is in the caller's memory: its address starts at 0 and its data at 8.
	VHAL_CHECK_EQ(memory[0], static_cast<uint8>(192));
	VHAL_CHECK_EQ(memory[8], thirty[0]);

	SixByteHeader readHeader;
	std::span<const uint8> data;
	VHAL_CHECK_EQ(queue.Front(readHeader, data), ResultStatus::ok);
	VHAL_CHECK(readHeader == header);
	VHAL_CHECK(SameBytes(data, thirty));
	queue.Pop();
	VHAL_CHECK(queue.Empty());
}


void TestExternalSpanLongerThanTheBudget() {
	// The queue uses its Bytes of the span only: the byte after them is never written.
	std::vector<uint8> memory(100U, 0xEE);
	VariableRecordQueue<SixByteHeader, 40U, Memory::External> queue{std::span<uint8>(memory)};
	VHAL_CHECK(queue.Ready());

	const SixByteHeader header{{1, 2, 3, 4}, 5};
	const std::vector<uint8> data = Pattern(32U, 0x03);
	VHAL_CHECK_EQ(queue.Push(header, std::span<const uint8>(data)), ResultStatus::ok);
	VHAL_CHECK_EQ(queue.Push(header, std::span<const uint8>()), ResultStatus::busy);
	VHAL_CHECK_EQ(memory[40], static_cast<uint8>(0xEE));
	VHAL_CHECK_EQ(memory[99], static_cast<uint8>(0xEE));
}


void TestExternalSpanTooShortIsNotReady() {
	std::vector<uint8> memory(39U, 0xEE);
	VariableRecordQueue<SixByteHeader, 40U, Memory::External> queue{std::span<uint8>(memory)};
	VHAL_CHECK(!queue.Ready());

	const SixByteHeader header{{1, 2, 3, 4}, 5};
	const std::vector<uint8> data = {1};
	VHAL_CHECK_EQ(queue.Push(header, std::span<const uint8>(data)), ResultStatus::notReady);
	VHAL_CHECK(queue.Empty());

	SixByteHeader readHeader;
	std::span<const uint8> readData;
	VHAL_CHECK_EQ(queue.Front(readHeader, readData), ResultStatus::empty);
	queue.Pop();
	queue.Clear();
	VHAL_CHECK(queue.Empty());
	VHAL_CHECK_EQ(memory[0], static_cast<uint8>(0xEE));
}


void TestExternalEmptySpanIsNotReady() {
	VariableRecordQueue<SixByteHeader, 40U, Memory::External> queue{std::span<uint8>()};
	VHAL_CHECK(!queue.Ready());

	const SixByteHeader header{};
	VHAL_CHECK_EQ(queue.Push(header, std::span<const uint8>()), ResultStatus::notReady);
	VHAL_CHECK(queue.Empty());
}


void TestClearEmptiesTheQueue() {
	VariableRecordQueue<ThreeByteHeader, 20> queue;
	const ThreeByteHeader header{5, 5, 5};
	const std::vector<uint8> five = Pattern(5, 0x50);
	VHAL_CHECK_EQ(queue.Push(header, std::span<const uint8>(five)), ResultStatus::ok);
	VHAL_CHECK_EQ(queue.Push(header, std::span<const uint8>(five)), ResultStatus::ok);

	queue.Clear();
	VHAL_CHECK(queue.Empty());

	ThreeByteHeader readHeader;
	std::span<const uint8> data;
	VHAL_CHECK_EQ(queue.Front(readHeader, data), ResultStatus::empty);

	// The whole budget is free again after a Clear.
	VHAL_CHECK_EQ(queue.Push(header, std::span<const uint8>(five)), ResultStatus::ok);
	VHAL_CHECK_EQ(queue.Push(header, std::span<const uint8>(five)), ResultStatus::ok);
	VHAL_CHECK_EQ(queue.Push(header, std::span<const uint8>(five)), ResultStatus::busy);
}


// A static queue is constant-initialised, so it needs no start-up code.
static constinit VariableRecordQueue<ThreeByteHeader, 32> staticQueue;


void TestStaticQueueStartsEmpty() {
	VHAL_CHECK(staticQueue.Ready());
	VHAL_CHECK(staticQueue.Empty());

	const ThreeByteHeader header{6, 6, 6};
	const std::vector<uint8> two = {0x66, 0x67};
	VHAL_CHECK_EQ(staticQueue.Push(header, std::span<const uint8>(two)), ResultStatus::ok);

	ThreeByteHeader readHeader;
	std::span<const uint8> data;
	VHAL_CHECK_EQ(staticQueue.Front(readHeader, data), ResultStatus::ok);
	VHAL_CHECK(readHeader == header);
	VHAL_CHECK(SameBytes(data, two));
	staticQueue.Pop();
	VHAL_CHECK(staticQueue.Empty());
}


// The queue against a deque of records: every push, pop and clear is checked against the budget and the order of the model.
void TestModelAgainstDeque() {
	constexpr std::size_t budget = 200U;
	constexpr std::size_t overhead = 5U;
	struct Record {
		ThreeByteHeader header;
		std::vector<uint8> data;
	};

	VariableRecordQueue<ThreeByteHeader, budget> queue;
	std::deque<Record> model;
	std::mt19937 random(2026U);

	for (std::size_t step = 0; step < 4000U; step++) {
		uint32 choice = random() % 10U;
		if (choice < 5U) {
			std::size_t length = random() % 40U;
			Record record;
			record.header = ThreeByteHeader{static_cast<uint8>(random()), static_cast<uint8>(random()), static_cast<uint8>(random())};
			for (std::size_t index = 0; index < length; index++) {
				record.data.push_back(static_cast<uint8>(random()));
			}

			std::size_t used = 0;
			for (const Record& held : model) {
				used += overhead + held.data.size();
			}

			ResultStatus expected = used + overhead + length <= budget ? ResultStatus::ok : ResultStatus::busy;
			VHAL_CHECK_EQ(queue.Push(record.header, std::span<const uint8>(record.data)), expected);
			if (expected == ResultStatus::ok) {
				model.push_back(record);
			}
		} else if (choice < 9U) {
			ThreeByteHeader header;
			std::span<const uint8> data;
			ResultStatus status = queue.Front(header, data);
			if (model.empty()) {
				VHAL_CHECK_EQ(status, ResultStatus::empty);
			} else {
				VHAL_CHECK_EQ(status, ResultStatus::ok);
				VHAL_CHECK(header == model.front().header);
				VHAL_CHECK(SameBytes(data, model.front().data));
				queue.Pop();
				model.pop_front();
			}
		} else {
			queue.Clear();
			model.clear();
		}

		VHAL_CHECK_EQ(queue.Empty(), model.empty());
	}
}


}


int main() {
	TestOrder();
	TestFullQueueRefusesAndKeepsTheOthers();
	TestEmptyRecord();
	TestExactFit();
	TestLongestData();
	TestOddHeaderAtAnyAddress();
	TestFrontSpanStaysValidUntilPop();
	TestClearEndsTheFrontSpan();
	TestExternalMemory();
	TestExternalSpanLongerThanTheBudget();
	TestExternalSpanTooShortIsNotReady();
	TestExternalEmptySpanIsNotReady();
	TestClearEmptiesTheQueue();
	TestStaticQueueStartsEmpty();
	TestModelAgainstDeque();

	return VhalCheck::Finish("TestVariableRecordQueue");
}
