// Host tests of OS::MailBox on the host port: the items that two threads pass in order, the copy of an item, the time-outs of a full and
// an empty box, and the calls from an interrupt, which do not wait. The program ends with std::_Exit, because its threads are detached.

#include <Utilities/DataTypes.h>
#include <OS/MailBox.h>
#include <OS/Rtos.h>

#include <HostTestSupport.h>
#include <VhalCheck.h>

#include <atomic>
#include <chrono>
#include <cstdint>


using namespace std::chrono_literals;
using HostTest::HostClock;


namespace {


constexpr int itemCount = 1000;


// Puts the numbers 1 to itemCount into the box, waiting for room, and then ends.
class Producer: public OS::ThreadStatic<512> {
public:
	OS::MailBox<int, 4>* target = nullptr;
	std::atomic<bool> finished { false };

	void Execute() override {
		for (int value = 1; value <= itemCount; value++) {
			int item = value;
			target->Put(item, OS::MailBox<int, 4>::waitForEver);
		}
		finished.store(true);
	}
};


// Takes an item after a delay and then ends. A put of a full box waits for this.
class DelayedGetter: public OS::ThreadStatic<512> {
public:
	OS::MailBox<int, 1>* target = nullptr;
	std::chrono::milliseconds delay = 0ms;
	std::atomic<bool> finished { false };

	void Execute() override {
		OS::Rtos::Sleep(delay);
		int item = 0;
		target->Get(item, OS::MailBox<int, 1>::waitForEver);
		finished.store(true);
	}
};


OS::MailBox<int, 4> stream;
Producer producer;
OS::MailBox<int, 1> single;
DelayedGetter delayedGetter;


void TestItemsPassInOrder() {
	producer.target = &stream;
	OS::Rtos::CreateThread(producer, OS::ThreadPriority::normal, "producer");

	int misordered = 0;
	int expected = 1;
	for (int received = 0; received < itemCount; received++) {
		int item = 0;
		if (!stream.Get(item, OS::MailBox<int, 4>::waitForEver)) {
			break;
		}

		if (item != expected) {
			misordered++;
		}
		expected++;
	}

	VHAL_CHECK(HostTest::WaitForFlag(producer.finished, 5000ms));
	VHAL_CHECK_EQ(misordered, 0);
	VHAL_CHECK_EQ(expected, itemCount + 1);
}


// The box keeps a copy: a change of the caller's item after the put does not change the item that is taken.
void TestPutCopiesItem() {
	OS::MailBox<int, 2> copies;
	int item = 7;
	VHAL_CHECK(copies.Put(item, 0ms));
	item = 8;

	int taken = 0;
	VHAL_CHECK(copies.Get(taken, 0ms));
	VHAL_CHECK_EQ(taken, 7);
}


void TestPutOnFullWithZeroTimeOut() {
	OS::MailBox<int, 1> full;
	int first = 1;
	VHAL_CHECK(full.Put(first, 0ms));

	int second = 2;
	HostClock::time_point start = HostClock::now();
	VHAL_CHECK(!full.Put(second, 0ms));
	HOST_CHECK_TIME(HostTest::MillisecondsSince(start), 0, HostTest::UpperBoundMs(1));
}


void TestGetOnEmptyWithTimeOut() {
	OS::MailBox<int, 1> empty;
	int item = 0;

	HostClock::time_point start = HostClock::now();
	VHAL_CHECK(!empty.Get(item, 5ms));
	HOST_CHECK_TIME(HostTest::MillisecondsSince(start), 5, HostTest::UpperBoundMs(5));
}


// A put of a full box waits until a get makes room, and the get is in another thread.
void TestPutWaitsForRoom() {
	int first = 5;
	VHAL_CHECK(single.Put(first, 0ms));

	delayedGetter.target = &single;
	delayedGetter.delay = 20ms;
	delayedGetter.finished.store(false);
	OS::Rtos::CreateThread(delayedGetter, OS::ThreadPriority::normal, "getter");

	int second = 6;
	HostClock::time_point start = HostClock::now();
	VHAL_CHECK(single.Put(second, OS::MailBox<int, 1>::waitForEver));
	std::int64_t waited = HostTest::MillisecondsSince(start);
	HOST_CHECK_TIME(waited, 20, HostTest::UpperBoundMs(20));
	VHAL_CHECK(HostTest::WaitForFlag(delayedGetter.finished, 2000ms));
}


// From an interrupt, a put and a get do not wait: a put of a full box and a get of an empty box return at once.
// The three calls are given a time-out of 100 ms each, so a call that waited would take far longer than the bound.
void TestInterruptPutAndGetDoNotWait() {
	OS::MailBox<int, 1> isrBox;
	int item = 9;
	bool firstPut = false;
	bool secondPut = true;
	bool getResult = false;
	bool emptyGet = true;
	int taken = 0;

	HostClock::time_point start = HostClock::now();
	OS::RtosWrapper::RunAsInterrupt([&]() {
		firstPut = isrBox.Put(item, 100ms);
		secondPut = isrBox.Put(item, 100ms);
		getResult = isrBox.Get(taken, 100ms);
		emptyGet = isrBox.Get(taken, 100ms);
	});
	std::int64_t elapsed = HostTest::MillisecondsSince(start);

	VHAL_CHECK(firstPut);
	VHAL_CHECK(!secondPut);
	VHAL_CHECK(getResult);
	VHAL_CHECK(!emptyGet);
	VHAL_CHECK_EQ(taken, 9);
	HOST_CHECK_TIME(elapsed, 0, HostTest::UpperBoundMs(10));
}


}


int main() {
	TestItemsPassInOrder();
	TestPutCopiesItem();
	TestPutOnFullWithZeroTimeOut();
	TestGetOnEmptyWithTimeOut();
	TestPutWaitsForRoom();
	TestInterruptPutAndGetDoNotWait();

	VhalCheck::ExitNow("TestHostMailBox");
}
