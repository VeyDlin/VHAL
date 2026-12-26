#include <VHAL.h>
#include <VhalCheck.h>
#include <Adapter/BleAdapter.h>
#include <Adapter/Port/Zephyr/Ble/BleEventQueue.h>
#include <Adapter/Port/Zephyr/Ble/BleTransmitBudget.h>
#include <algorithm>
#include <cstddef>
#include <random>
#include <vector>


// Host tests of the two parts of the Zephyr port that do not need Zephyr: the queue of the events that wait for the application, and the count
// of the ATT buffers that the adapter holds.


namespace {


using Event = BleAdapter::Event;
using Queue = BleEventQueue<2, 3>;
using Entry = Queue::Entry;


Entry Make(Event event, BleAdapter::ConnectionHandle connection = BleAdapter::invalidConnection, uint16 generation = 0U) {
	Entry entry;
	entry.event = event;
	entry.connection = connection;
	entry.generation = generation;
	return entry;
}


Entry Change(BleAdapter::Characteristic& characteristic, BleAdapter::ConnectionHandle connection, uint16 generation, bool notify) {
	Entry entry;
	entry.connection = connection;
	entry.generation = generation;
	entry.characteristic = &characteristic;
	entry.notify = notify;
	return entry;
}


std::vector<Entry> TakeAll(Queue& queue) {
	std::vector<Entry> result;
	Entry entry;
	while (queue.Pop(entry)) {
		result.push_back(entry);
	}

	return result;
}


bool Is(const Entry& entry, Event event, BleAdapter::ConnectionHandle connection, uint16 generation) {
	return !entry.IsSubscription() && entry.event == event && entry.BelongsTo(connection, generation);
}


void TestOrderIsKept() {
	Queue queue;
	VHAL_CHECK(queue.Push(Make(Event::Connected, 0, 1)));
	VHAL_CHECK(queue.Push(Make(Event::MtuChanged, 0, 1)));
	VHAL_CHECK(queue.Push(Make(Event::Connected, 1, 1)));
	VHAL_CHECK(queue.Push(Make(Event::Disconnected, 0, 1)));
	VHAL_CHECK(queue.Push(Make(Event::Connected, 0, 2)));

	std::vector<Entry> taken = TakeAll(queue);
	VHAL_CHECK_EQ(taken.size(), std::size_t(5U));
	VHAL_CHECK(Is(taken[0], Event::Connected, 0, 1));
	VHAL_CHECK(Is(taken[1], Event::MtuChanged, 0, 1));
	VHAL_CHECK(Is(taken[2], Event::Connected, 1, 1));
	VHAL_CHECK(Is(taken[3], Event::Disconnected, 0, 1));
	VHAL_CHECK(Is(taken[4], Event::Connected, 0, 2));
	VHAL_CHECK(queue.IsEmpty());
}


// A state that is told twice before the application has heard of it is told once. The same event of another connection on the index is another
// one.
void TestStatesAreMerged() {
	Queue queue;
	for (int repeat = 0; repeat < 5; repeat++) {
		VHAL_CHECK(queue.Push(Make(Event::MtuChanged, 0, 1)));
		VHAL_CHECK(queue.Push(Make(Event::SecurityChanged, 0, 1)));
		VHAL_CHECK(queue.Push(Make(Event::PairingFailed, 0, 1)));
		VHAL_CHECK(queue.Push(Make(Event::ScanStopped)));
	}

	VHAL_CHECK_EQ(queue.GetCount(), uint16(4U));
	VHAL_CHECK(queue.Push(Make(Event::MtuChanged, 0, 2)));
	VHAL_CHECK(queue.Push(Make(Event::MtuChanged, 1, 1)));
	VHAL_CHECK_EQ(queue.GetCount(), uint16(6U));
}


// The last flags of a characteristic are the ones the application gets, in the place of the first change.
void TestSubscriptionTakesTheLastFlags() {
	BleAdapter::CharacteristicStatic<1> first { 0x2A19, { .notify = true } };
	BleAdapter::CharacteristicStatic<1> second { 0x2A1A, { .notify = true } };
	Queue queue;
	VHAL_CHECK(queue.Push(Change(first, 0, 1, true)));
	VHAL_CHECK(queue.Push(Change(second, 0, 1, true)));
	VHAL_CHECK(queue.Push(Change(first, 0, 1, false)));
	VHAL_CHECK(queue.Push(Change(first, 0, 2, true)));

	std::vector<Entry> taken = TakeAll(queue);
	VHAL_CHECK_EQ(taken.size(), std::size_t(3U));
	VHAL_CHECK(taken[0].characteristic == &first && !taken[0].notify && taken[0].generation == 1U);
	VHAL_CHECK(taken[1].characteristic == &second && taken[1].notify);
	VHAL_CHECK(taken[2].characteristic == &first && taken[2].notify && taken[2].generation == 2U);
}


// The changes of a connection leave with it. Those of the connection that follows on the same index stay.
void TestSubscriptionsEndWithTheConnection() {
	BleAdapter::CharacteristicStatic<1> characteristic { 0x2A19, { .notify = true } };
	Queue queue;
	VHAL_CHECK(queue.Push(Change(characteristic, 0, 1, true)));
	VHAL_CHECK(queue.Push(Change(characteristic, 1, 1, true)));
	VHAL_CHECK(queue.Push(Make(Event::Disconnected, 0, 1)));
	VHAL_CHECK(queue.Push(Make(Event::Connected, 0, 2)));
	VHAL_CHECK(queue.Push(Change(characteristic, 0, 2, true)));

	std::vector<Entry> taken = TakeAll(queue);
	VHAL_CHECK_EQ(taken.size(), std::size_t(4U));
	VHAL_CHECK(taken[0].IsSubscription() && taken[0].BelongsTo(1, 1));
	VHAL_CHECK(Is(taken[1], Event::Disconnected, 0, 1));
	VHAL_CHECK(Is(taken[2], Event::Connected, 0, 2));
	VHAL_CHECK(taken[3].IsSubscription() && taken[3].BelongsTo(0, 2));
}


// A callback of the application blocks while one peer connects and leaves a thousand times. The events of the other connection stay, and what is
// left of the first index is still a right sequence: each Connected has its Disconnected behind it, and the last connection is there.
void TestOnePeerCannotPushOutAnother() {
	Queue queue;
	VHAL_CHECK(queue.Push(Make(Event::Connected, 1, 1)));
	VHAL_CHECK(queue.Push(Make(Event::SecurityChanged, 1, 1)));
	for (uint16 generation = 1U; generation <= 1000U; generation++) {
		VHAL_CHECK(queue.Push(Make(Event::Connected, 0, generation)));
		VHAL_CHECK(queue.Push(Make(Event::MtuChanged, 0, generation)));
		VHAL_CHECK(queue.Push(Make(Event::Disconnected, 0, generation)));
	}

	VHAL_CHECK(queue.Push(Make(Event::Connected, 0, 1001)));
	VHAL_CHECK(queue.Push(Make(Event::Disconnected, 1, 1)));

	std::vector<Entry> taken = TakeAll(queue);
	VHAL_CHECK(Is(taken[0], Event::Connected, 1, 1));
	VHAL_CHECK(Is(taken[1], Event::SecurityChanged, 1, 1));
	VHAL_CHECK(Is(taken.back(), Event::Disconnected, 1, 1));

	uint16 open = 0U;
	uint16 last = 0U;
	for (const Entry& entry : taken) {
		if (entry.connection != 0) {
			continue;
		}

		VHAL_CHECK(entry.generation >= last);
		last = entry.generation;
		if (entry.event == Event::Connected) {
			VHAL_CHECK_EQ(open, uint16(0U));
			open = entry.generation;
		} else if (entry.event == Event::Disconnected) {
			VHAL_CHECK_EQ(open, entry.generation);
			open = 0U;
		}
	}

	VHAL_CHECK_EQ(open, uint16(1001U));
}


// The application waits for the connection it asked for, so such a connection is not taken out.
void TestCentralConnectionStays() {
	Queue queue;
	Entry begin = Make(Event::Connected, 0, 1);
	begin.central = true;
	VHAL_CHECK(queue.Push(begin));
	VHAL_CHECK(queue.Push(Make(Event::Disconnected, 0, 1)));
	for (uint16 generation = 2U; generation < 40U; generation++) {
		VHAL_CHECK(queue.Push(Make(Event::Connected, 0, generation)));
		VHAL_CHECK(queue.Push(Make(Event::Disconnected, 0, generation)));
	}

	std::vector<Entry> taken = TakeAll(queue);
	VHAL_CHECK(Is(taken[0], Event::Connected, 0, 1));
	VHAL_CHECK(taken[0].central);
	VHAL_CHECK(Is(taken[1], Event::Disconnected, 0, 1));
	VHAL_CHECK(Is(taken.back(), Event::Disconnected, 0, 39));
}


// Random peers and a slow application, as the adapter uses the queue. Nothing of a connection that lasts is lost, and the application never gets an
// event of a connection that it does not know.
void TestRandomTraffic() {
	BleAdapter::CharacteristicStatic<1> first { 0x2A19, { .notify = true } };
	BleAdapter::CharacteristicStatic<1> second { 0x2A1A, { .notify = true } };
	BleAdapter::CharacteristicStatic<1> third { 0x2A1B, { .notify = true } };
	BleAdapter::Characteristic *const characteristics[3] = { &first, &second, &third };
	std::mt19937 random(20261226U);
	Queue queue;
	bool linked[2] = {};
	uint16 generation[2] = {};
	uint16 told[2] = {};
	for (int step = 0; step < 200000; step++) {
		uint16 index = static_cast<uint16>(random() % 2U);
		uint32 action = random() % 16U;
		if (action < 5U) {
			linked[index] = !linked[index];
			if (linked[index]) {
				generation[index]++;
			}

			VHAL_CHECK(queue.Push(Make(linked[index] ? Event::Connected : Event::Disconnected, index, generation[index])));
		} else if (action < 9U && linked[index]) {
			const Event states[3] = { Event::MtuChanged, Event::SecurityChanged, Event::PairingFailed };
			VHAL_CHECK(queue.Push(Make(states[random() % 3U], index, generation[index])));
		} else if (action < 12U && linked[index]) {
			VHAL_CHECK(queue.Push(Change(*characteristics[random() % 3U], index, generation[index], random() % 2U == 0U)));
		} else if (action < 14U) {
			Entry entry;
			if (queue.Pop(entry)) {
				uint16& current = told[entry.connection];
				if (!entry.IsSubscription() && entry.event == Event::Connected) {
					VHAL_CHECK_EQ(current, uint16(0U));
					current = entry.generation;
				} else {
					VHAL_CHECK_EQ(current, entry.generation);
					if (!entry.IsSubscription() && entry.event == Event::Disconnected) {
						current = 0U;
					}
				}
			}
		}

		VHAL_CHECK(queue.GetCount() <= Queue::capacity);
	}
}


void TestBudgetKeepsOneForTheHost() {
	using Budget = BleTransmitBudget<2, 4>;
	void *tags[4] = {};
	VHAL_CHECK(Budget::Take(0, tags[0]));
	VHAL_CHECK(Budget::Take(1, tags[1]));
	VHAL_CHECK(Budget::Take(0, tags[2]));
	VHAL_CHECK(!Budget::Take(1, tags[3]));

	Budget::Give(tags[1]);
	VHAL_CHECK(Budget::Take(1, tags[3]));
	VHAL_CHECK(!Budget::Take(0, tags[1]));

	// The end of connection 0 gives back both of its buffers. Their late reports change nothing for the connection that follows.
	Budget::Restart(0);
	void *next = nullptr;
	VHAL_CHECK(Budget::Take(0, next));
	Budget::Give(tags[0]);
	Budget::Give(tags[2]);
	VHAL_CHECK(Budget::Take(0, tags[0]));
	VHAL_CHECK(!Budget::Take(0, tags[2]));

	// A buffer that is given twice counts once.
	Budget::Give(tags[3]);
	Budget::Give(tags[3]);
	VHAL_CHECK(Budget::Take(1, tags[3]));
	VHAL_CHECK(!Budget::Take(1, tags[2]));
	VHAL_CHECK(!Budget::Take(7, tags[2]));
}


}


int main() {
	TestOrderIsKept();
	TestStatesAreMerged();
	TestSubscriptionTakesTheLastFlags();
	TestSubscriptionsEndWithTheConnection();
	TestOnePeerCannotPushOutAnother();
	TestCentralConnectionStays();
	TestRandomTraffic();
	TestBudgetKeepsOneForTheHost();
	return VhalCheck::Finish("TestBleEventQueue");
}
