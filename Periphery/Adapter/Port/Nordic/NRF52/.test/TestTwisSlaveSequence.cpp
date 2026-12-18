#include <Adapter/Port/Nordic/NRF52/Helper/TwisSlaveSequence.h>
#include <array>
#include <cstdio>
#include <functional>
#include <vector>


// Host tests of the TWIS slave rules: the callback order of a write, a read, a repeated START and a probe, the receive past the buffer,
// the hold and its release, a stop and an error during a hold, a stop inside the callback, and the calls with no hold. The expected
// events are written by hand from the contract (I2cAdapter.h, the callback order) and the TWIS rules (the PREPARERX and PREPARETX
// tasks, the RXD.AMOUNT and the OVERFLOW error), not from the code under test.


namespace {


int failureCount = 0;


enum class EventKind : uint8 {
	addressMatch,
	read,
	write,
	stop,
	endTransfer,
	overUnderRun
};


struct Event {
	EventKind kind = EventKind::addressMatch;
	uint8 value = 0;

	bool operator==(const Event& other) const = default;
};


// Records the callbacks in order. The address match runs onMatch, so a test can hold, stop or count the matches.
struct RecordingSink {
	std::vector<Event> events;
	std::function<void(bool)> onMatch;
	std::function<void()> onByte;
	uint8 nextTransmitByte = 0x40;

	void AddressMatch(bool isRead) {
		events.push_back(Event{ EventKind::addressMatch, static_cast<uint8>(isRead ? 1U : 0U) });
		if(onMatch) {
			onMatch(isRead);
		}
	}

	void Read(uint8 data) {
		events.push_back(Event{ EventKind::read, data });
		if (onByte) {
			onByte();
		}
	}

	uint8 Write() {
		const uint8 data = nextTransmitByte;
		nextTransmitByte++;
		events.push_back(Event{ EventKind::write, data });
		if (onByte) {
			onByte();
		}
		return data;
	}

	void Stop(bool wasRead) {
		events.push_back(Event{ EventKind::stop, static_cast<uint8>(wasRead ? 1U : 0U) });
	}

	void EndTransfer() {
		events.push_back(Event{ EventKind::endTransfer, 0 });
	}

	void OverUnderRun() {
		events.push_back(Event{ EventKind::overUnderRun, 0 });
	}
};


using Sequence = TwisSlaveSequence;


// The events of a match: a write address match and a read address match.
const Event writeMatch{ EventKind::addressMatch, 0 };
const Event readMatch{ EventKind::addressMatch, 1 };
const Event overflowError{ EventKind::overUnderRun, 0 };
const Event stopAfterWrite{ EventKind::stop, 0 };
const Event stopAfterRead{ EventKind::stop, 1 };
const Event endOfTransfer{ EventKind::endTransfer, 0 };


Event ReadByte(uint8 data) {
	return Event{ EventKind::read, data };
}


Event WriteByte(uint8 data) {
	return Event{ EventKind::write, data };
}


void ExpectEqual(long long actual, long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestTwisSlaveSequence.cpp:%d: %s is %lld, expected %lld\n", line, expression, actual, expected);
	}
}


void ExpectTrue(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestTwisSlaveSequence.cpp:%d: %s is false\n", line, expression);
	}
}


void ExpectEvents(const std::vector<Event>& actual, const std::vector<Event>& expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestTwisSlaveSequence.cpp:%d: %s has %zu events, expected %zu\n", line, expression, actual.size(),
			expected.size());
	}
}


#define SC_EQ(actual, expected) ExpectEqual(static_cast<long long>(actual), static_cast<long long>(expected), #actual, __LINE__)
#define SC_TRUE(condition) ExpectTrue((condition), #condition, __LINE__)
#define SC_EVENTS(actual, ...) ExpectEvents((actual), std::vector<Event>(__VA_ARGS__), #actual, __LINE__)


// The two buffers of the tests: a receive buffer of three bytes and a transmit buffer of four.
struct Buffers {
	std::array<uint8, 3> receive{};
	std::array<uint8, 4> transmit{};
};


void TestWriteThenStopDeliversBytesAfterStop() {
	Buffers buffers;
	Sequence sequence;
	sequence.SetBuffers(buffers.receive, buffers.transmit);
	SC_EQ(sequence.StartListen(), ResultStatus::ok);

	RecordingSink sink;
	SC_EQ(sequence.OnWriteEvent(0, sink) == Sequence::Action::prepareReceive, true);
	SC_EVENTS(sink.events, std::vector<Event>{ writeMatch });

	// The hardware stores the three bytes of the write in the receive buffer; the STOPPED event reports the count.
	buffers.receive = { 0x11, 0x22, 0x33 };
	SC_EQ(sequence.OnStoppedEvent(3, sink) == Sequence::Action::none, true);
	SC_EVENTS(sink.events, std::vector<Event>{
		writeMatch, ReadByte(0x11), ReadByte(0x22), ReadByte(0x33), stopAfterWrite, endOfTransfer });
}


void TestReadFillsTransmitThenStops() {
	Buffers buffers;
	Sequence sequence;
	sequence.SetBuffers(buffers.receive, buffers.transmit);
	SC_EQ(sequence.StartListen(), ResultStatus::ok);

	RecordingSink sink;
	SC_EQ(sequence.OnReadEvent(0, sink) == Sequence::Action::prepareTransmit, true);
	// The transmit buffer is filled by Write before PREPARETX, one call per byte of the buffer.
	SC_EVENTS(sink.events, std::vector<Event>{
		readMatch, WriteByte(0x40), WriteByte(0x41), WriteByte(0x42), WriteByte(0x43) });
	SC_EQ(buffers.transmit[0], 0x40);
	SC_EQ(buffers.transmit[3], 0x43);

	SC_EQ(sequence.OnStoppedEvent(0, sink) == Sequence::Action::none, true);
	SC_EVENTS(sink.events, std::vector<Event>{
		readMatch, WriteByte(0x40), WriteByte(0x41), WriteByte(0x42), WriteByte(0x43), stopAfterRead, endOfTransfer });
}


void TestRepeatedStartEndsWriteWithoutStop() {
	Buffers buffers;
	Sequence sequence;
	sequence.SetBuffers(buffers.receive, buffers.transmit);
	SC_EQ(sequence.StartListen(), ResultStatus::ok);

	RecordingSink sink;
	SC_EQ(sequence.OnWriteEvent(0, sink) == Sequence::Action::prepareReceive, true);

	// The master sends two bytes, then a repeated START with a read: no STOPPED comes between the write and the read.
	buffers.receive = { 0xA1, 0xA2, 0x00 };
	SC_EQ(sequence.OnReadEvent(2, sink) == Sequence::Action::prepareTransmit, true);
	SC_EVENTS(sink.events, std::vector<Event>{
		writeMatch, ReadByte(0xA1), ReadByte(0xA2), readMatch, WriteByte(0x40), WriteByte(0x41), WriteByte(0x42), WriteByte(0x43) });

	// The read ends with its own STOPPED, which gives one Stop and one EndTransfer for the whole pair.
	SC_EQ(sequence.OnStoppedEvent(0, sink) == Sequence::Action::none, true);
	SC_EVENTS(sink.events, std::vector<Event>{
		writeMatch, ReadByte(0xA1), ReadByte(0xA2), readMatch, WriteByte(0x40), WriteByte(0x41), WriteByte(0x42), WriteByte(0x43),
		stopAfterRead, endOfTransfer });
}


void TestProbeWriteWithoutDataStopsEmpty() {
	Buffers buffers;
	Sequence sequence;
	sequence.SetBuffers(buffers.receive, buffers.transmit);
	SC_EQ(sequence.StartListen(), ResultStatus::ok);

	RecordingSink sink;
	SC_EQ(sequence.OnWriteEvent(0, sink) == Sequence::Action::prepareReceive, true);
	SC_EQ(sequence.OnStoppedEvent(0, sink) == Sequence::Action::none, true);
	SC_EVENTS(sink.events, std::vector<Event>{ writeMatch, stopAfterWrite, endOfTransfer });
}


void TestReceivePastBufferEndsWriteWithOverUnderRun() {
	std::array<uint8, 2> receive{};
	std::array<uint8, 4> transmit{};
	Sequence sequence;
	sequence.SetBuffers(receive, transmit);
	SC_EQ(sequence.StartListen(), ResultStatus::ok);

	RecordingSink sink;
	SC_EQ(sequence.OnWriteEvent(0, sink) == Sequence::Action::prepareReceive, true);

	// The master sends past the two-byte buffer: the overflow error comes while the write is open. The error ends the write (ruling
	// 35), so the STOPPED event that follows delivers nothing and gives no Stop or EndTransfer.
	SC_EQ(sequence.OnErrorEvent(true, sink) == Sequence::Action::none, true);
	receive = { 0x01, 0x02 };
	SC_EQ(sequence.OnStoppedEvent(5, sink) == Sequence::Action::none, true);
	SC_EVENTS(sink.events, std::vector<Event>{ writeMatch, overflowError });
}


void TestOverReadIsNotAnError() {
	Buffers buffers;
	Sequence sequence;
	sequence.SetBuffers(buffers.receive, buffers.transmit);
	SC_EQ(sequence.StartListen(), ResultStatus::ok);

	// The master reads past the transmit buffer: the ORC byte is sent, and the error is OVERREAD, which the adapter passes as no
	// overflow. Nothing is reported and the read goes on to its STOPPED.
	RecordingSink sink;
	SC_EQ(sequence.OnReadEvent(0, sink) == Sequence::Action::prepareTransmit, true);
	SC_EQ(sequence.OnErrorEvent(false, sink) == Sequence::Action::none, true);
	SC_EQ(sequence.OnStoppedEvent(0, sink) == Sequence::Action::none, true);
	SC_EVENTS(sink.events, std::vector<Event>{
		readMatch, WriteByte(0x40), WriteByte(0x41), WriteByte(0x42), WriteByte(0x43), stopAfterRead, endOfTransfer });
}


void TestWriteHoldPreparesNothingUntilRelease() {
	bool wasRead = false;
	Buffers buffers;
	Sequence sequence;
	sequence.SetBuffers(buffers.receive, buffers.transmit);
	SC_EQ(sequence.StartListen(), ResultStatus::ok);

	RecordingSink sink;
	int matchCount = 0;
	sink.onMatch = [&sequence, &matchCount](bool) {
		if (matchCount == 0) {
			SC_EQ(sequence.RequestHold(), ResultStatus::ok);
		}
		matchCount++;
	};

	// The hold: the match is called, and no PREPARERX is returned.
	SC_EQ(sequence.OnWriteEvent(0, sink) == Sequence::Action::none, true);
	SC_EVENTS(sink.events, std::vector<Event>{ writeMatch });

	// ReleaseSlave takes the pending hold, and the replay calls the match a second time, which now prepares.
	SC_TRUE(sequence.TakeHold(wasRead));
	SC_EQ(sequence.Replay(wasRead, sink) == Sequence::Action::prepareReceive, true);
	SC_EVENTS(sink.events, std::vector<Event>{ writeMatch, writeMatch });
}


void TestReadHoldFillsNothingUntilRelease() {
	bool wasRead = false;
	Buffers buffers;
	Sequence sequence;
	sequence.SetBuffers(buffers.receive, buffers.transmit);
	SC_EQ(sequence.StartListen(), ResultStatus::ok);

	RecordingSink sink;
	int matchCount = 0;
	sink.onMatch = [&sequence, &matchCount](bool) {
		if (matchCount == 0) {
			SC_EQ(sequence.RequestHold(), ResultStatus::ok);
		}
		matchCount++;
	};

	// Held: the transmit buffer is not filled and PREPARETX is not returned.
	SC_EQ(sequence.OnReadEvent(0, sink) == Sequence::Action::none, true);
	SC_EVENTS(sink.events, std::vector<Event>{ readMatch });
	SC_EQ(buffers.transmit[0], 0x00);

	SC_TRUE(sequence.TakeHold(wasRead));
	SC_EQ(sequence.Replay(wasRead, sink) == Sequence::Action::prepareTransmit, true);
	SC_EVENTS(sink.events, std::vector<Event>{
		readMatch, readMatch, WriteByte(0x40), WriteByte(0x41), WriteByte(0x42), WriteByte(0x43) });
}


void TestStopInCallbackArmsNothing() {
	bool wasRead = false;
	Buffers buffers;
	Sequence sequence;
	sequence.SetBuffers(buffers.receive, buffers.transmit);
	SC_EQ(sequence.StartListen(), ResultStatus::ok);

	RecordingSink sink;
	sink.onMatch = [&sequence](bool) {
		sequence.StopListen();
		// A hold requested after the stop has nothing to hold.
		SC_EQ(sequence.RequestHold(), ResultStatus::notSupported);
	};

	SC_EQ(sequence.OnReadEvent(0, sink) == Sequence::Action::none, true);
	SC_EVENTS(sink.events, std::vector<Event>{ readMatch });
	SC_TRUE(!sequence.Listening());
	SC_EQ(buffers.transmit[0], 0x00);
	SC_TRUE(!sequence.TakeHold(wasRead));
	SC_EQ(sequence.Replay(wasRead, sink) == Sequence::Action::none, true);
	SC_EVENTS(sink.events, std::vector<Event>{ readMatch });
}


void TestStopDuringHoldReleasesNothing() {
	bool wasRead = false;
	Buffers buffers;
	Sequence sequence;
	sequence.SetBuffers(buffers.receive, buffers.transmit);
	SC_EQ(sequence.StartListen(), ResultStatus::ok);

	RecordingSink sink;
	sink.onMatch = [&sequence](bool) {
		SC_EQ(sequence.RequestHold(), ResultStatus::ok);
	};

	SC_EQ(sequence.OnWriteEvent(0, sink) == Sequence::Action::none, true);
	sequence.StopListen();

	// The stop clears the hold: the release finds nothing, and no replay runs.
	SC_TRUE(!sequence.TakeHold(wasRead));
	SC_EQ(sequence.Replay(wasRead, sink) == Sequence::Action::none, true);
	SC_EVENTS(sink.events, std::vector<Event>{ writeMatch });
}


void TestErrorDuringHoldEndsHoldWithoutReplay() {
	bool wasRead = false;
	Buffers buffers;
	Sequence sequence;
	sequence.SetBuffers(buffers.receive, buffers.transmit);
	SC_EQ(sequence.StartListen(), ResultStatus::ok);

	RecordingSink sink;
	sink.onMatch = [&sequence](bool) {
		SC_EQ(sequence.RequestHold(), ResultStatus::ok);
	};

	SC_EQ(sequence.OnWriteEvent(0, sink) == Sequence::Action::none, true);

	// The error ends the hold and asks the adapter to stop the transfer. The error is reported once.
	SC_EQ(sequence.OnErrorEvent(true, sink) == Sequence::Action::stop, true);
	SC_TRUE(!sequence.TakeHold(wasRead));
	SC_EVENTS(sink.events, std::vector<Event>{ writeMatch, overflowError });

	// The error ended the transfer (ruling 35): its STOPPED gives no Stop, no EndTransfer and no second match.
	SC_EQ(sequence.OnStoppedEvent(0, sink) == Sequence::Action::none, true);
	SC_EVENTS(sink.events, std::vector<Event>{ writeMatch, overflowError });
}


void TestStopWithoutHoldIsQuiet() {
	bool wasRead = false;
	Buffers buffers;
	Sequence sequence;
	sequence.SetBuffers(buffers.receive, buffers.transmit);
	SC_EQ(sequence.StartListen(), ResultStatus::ok);
	SC_TRUE(sequence.Listening());

	RecordingSink sink;
	sequence.StopListen();
	SC_TRUE(!sequence.Listening());
	SC_TRUE(!sequence.TakeHold(wasRead));
	SC_EQ(sequence.Replay(wasRead, sink) == Sequence::Action::none, true);
	SC_EVENTS(sink.events, std::vector<Event>{});
}


void TestReleaseWithoutHoldIsNoOp() {
	bool wasRead = false;
	Buffers buffers;
	Sequence sequence;
	sequence.SetBuffers(buffers.receive, buffers.transmit);
	SC_EQ(sequence.StartListen(), ResultStatus::ok);

	RecordingSink sink;
	SC_TRUE(!sequence.TakeHold(wasRead));
	SC_EVENTS(sink.events, std::vector<Event>{});
}


void TestHoldOutsideCallbackIsBusy() {
	bool wasRead = false;
	Buffers buffers;
	Sequence sequence;
	sequence.SetBuffers(buffers.receive, buffers.transmit);
	SC_EQ(sequence.StartListen(), ResultStatus::ok);

	SC_EQ(sequence.RequestHold(), ResultStatus::busy);
	SC_TRUE(!sequence.TakeHold(wasRead));
}


void TestStartNeedsBothBuffers() {
	Buffers buffers;
	Sequence sequence;
	SC_EQ(sequence.StartListen(), ResultStatus::invalidParameter);

	std::array<uint8, 0> noReceive{};
	sequence.SetBuffers(noReceive, buffers.transmit);
	SC_EQ(sequence.StartListen(), ResultStatus::invalidParameter);
	SC_TRUE(!sequence.Listening());

	sequence.SetBuffers(buffers.receive, buffers.transmit);
	SC_EQ(sequence.StartListen(), ResultStatus::ok);
	SC_TRUE(sequence.Listening());
}


// A second hold in the replayed callback is allowed (the STM32 ports test it too): the replay holds again, nothing is prepared, and
// the next release replays the match once more and serves it.
void TestSecondHoldInReplay() {
	Buffers buffers;
	Sequence sequence;
	sequence.SetBuffers(buffers.receive, buffers.transmit);
	SC_EQ(sequence.StartListen(), ResultStatus::ok);

	RecordingSink sink;
	int matchCount = 0;
	sink.onMatch = [&sequence, &matchCount](bool) {
		// The first and the second match hold; the third serves.
		if (matchCount < 2) {
			SC_EQ(sequence.RequestHold(), ResultStatus::ok);
		}
		matchCount++;
	};

	bool wasRead = false;
	SC_EQ(sequence.OnWriteEvent(0, sink) == Sequence::Action::none, true);
	SC_TRUE(sequence.TakeHold(wasRead));
	SC_EQ(sequence.Replay(wasRead, sink) == Sequence::Action::none, true);
	SC_EVENTS(sink.events, std::vector<Event>{ writeMatch, writeMatch });

	SC_TRUE(sequence.TakeHold(wasRead));
	SC_EQ(sequence.Replay(wasRead, sink) == Sequence::Action::prepareReceive, true);
	SC_EVENTS(sink.events, std::vector<Event>{ writeMatch, writeMatch, writeMatch });
	SC_TRUE(!sequence.TakeHold(wasRead));
}


// The buffers cannot change while the listen is on: the transfers read and write them. A change after the stop takes effect.
void TestBuffersCannotChangeWhileListening() {
	Buffers buffers;
	Sequence sequence;
	SC_EQ(sequence.SetBuffers(buffers.receive, buffers.transmit), ResultStatus::ok);
	SC_EQ(sequence.StartListen(), ResultStatus::ok);

	std::array<uint8, 3> otherReceive{};
	SC_EQ(sequence.SetBuffers(otherReceive, buffers.transmit), ResultStatus::busy);
	SC_TRUE(sequence.ReceiveBuffer().data() == buffers.receive.data());

	sequence.StopListen();
	SC_EQ(sequence.SetBuffers(otherReceive, buffers.transmit), ResultStatus::ok);
	SC_TRUE(sequence.ReceiveBuffer().data() == otherReceive.data());
}


// A replay that another task runs is in progress until EndReplay: a stop from another task waits for it (ruling 34), and the owner does not.
void TestReplayOfAnotherTaskMakesStopWait() {
	bool wasRead = false;
	char ownerTask = 0;
	char otherTask = 0;
	Buffers buffers;
	Sequence sequence;
	sequence.SetBuffers(buffers.receive, buffers.transmit);
	SC_EQ(sequence.StartListen(), ResultStatus::ok);

	RecordingSink sink;
	sink.onMatch = [&sequence](bool) {
		SC_EQ(sequence.RequestHold(), ResultStatus::ok);
	};
	SC_EQ(sequence.OnReadEvent(0, sink) == Sequence::Action::none, true);

	SC_TRUE(sequence.TakeHold(wasRead));
	sequence.BeginReplay(&ownerTask);
	SC_TRUE(sequence.ReplayOfAnotherTask(&otherTask));
	SC_TRUE(!sequence.ReplayOfAnotherTask(&ownerTask));

	sink.onMatch = nullptr;
	SC_EQ(sequence.Replay(wasRead, sink) == Sequence::Action::prepareTransmit, true);
	SC_TRUE(sequence.ReplayOfAnotherTask(&otherTask));
	sequence.EndReplay();
	SC_TRUE(!sequence.ReplayOfAnotherTask(&otherTask));
}


// A stop from inside the replay's own callback is the owner's: it does not wait, and the callback's stop leaves no prepare behind.
void TestStopInsideOwnReplayDoesNotWait() {
	bool wasRead = false;
	char ownerTask = 0;
	Buffers buffers;
	Sequence sequence;
	sequence.SetBuffers(buffers.receive, buffers.transmit);
	SC_EQ(sequence.StartListen(), ResultStatus::ok);

	RecordingSink sink;
	int matchCount = 0;
	sink.onMatch = [&sequence, &matchCount, &ownerTask](bool) {
		if (matchCount == 0) {
			SC_EQ(sequence.RequestHold(), ResultStatus::ok);
		}
		if (matchCount == 1) {
			SC_TRUE(!sequence.ReplayOfAnotherTask(&ownerTask));
			sequence.StopListen();
		}
		matchCount++;
	};
	SC_EQ(sequence.OnReadEvent(0, sink) == Sequence::Action::none, true);
	SC_TRUE(sequence.TakeHold(wasRead));
	sequence.BeginReplay(&ownerTask);
	SC_EQ(sequence.Replay(wasRead, sink) == Sequence::Action::none, true);
	sequence.EndReplay();
	SC_TRUE(!sequence.ReplayOfAnotherTask(&ownerTask));
	SC_EVENTS(sink.events, std::vector<Event>{ readMatch, readMatch });
}


// Busy covers the listen and the hold: SetParameters and the buffers are refused while it is true (ruling 36).
void TestBusyWhileListenOrHold() {
	bool wasRead = false;
	Buffers buffers;
	Sequence sequence;
	sequence.SetBuffers(buffers.receive, buffers.transmit);
	SC_TRUE(!sequence.Busy());

	SC_EQ(sequence.StartListen(), ResultStatus::ok);
	SC_TRUE(sequence.Busy());

	RecordingSink sink;
	sink.onMatch = [&sequence](bool) {
		SC_EQ(sequence.RequestHold(), ResultStatus::ok);
	};
	SC_EQ(sequence.OnWriteEvent(0, sink) == Sequence::Action::none, true);
	SC_TRUE(sequence.Busy());
	SC_TRUE(sequence.TakeHold(wasRead));
	SC_TRUE(sequence.Busy());

	sequence.StopListen();
	SC_TRUE(!sequence.Busy());
}


// The replay returns its prepare, and the adapter arms it inside the critical section of the stop. A stop that lands before the arm
// leaves Admitted with none, so no PREPARE is triggered after the stop (the stop of StopSlaveListen).
void TestStopBeforeArmPreparesNothing() {
	bool wasRead = false;
	Buffers buffers;
	Sequence sequence;
	sequence.SetBuffers(buffers.receive, buffers.transmit);
	SC_EQ(sequence.StartListen(), ResultStatus::ok);

	RecordingSink sink;
	int matchCount = 0;
	sink.onMatch = [&sequence, &matchCount](bool) {
		if (matchCount == 0) {
			SC_EQ(sequence.RequestHold(), ResultStatus::ok);
		}
		matchCount++;
	};

	SC_EQ(sequence.OnWriteEvent(0, sink) == Sequence::Action::none, true);
	SC_TRUE(sequence.TakeHold(wasRead));

	Sequence::Action action = sequence.Replay(wasRead, sink);
	SC_EQ(action == Sequence::Action::prepareReceive, true);
	SC_EQ(sequence.Admitted(action) == Sequence::Action::prepareReceive, true);

	sequence.StopListen();
	SC_EQ(sequence.Admitted(action) == Sequence::Action::none, true);
}


// A stop inside a Write of the fill ends the fill there: no later Write runs and nothing is prepared (ruling 34).
void TestStopInsideFillEndsIt() {
	Buffers buffers;
	Sequence sequence;
	sequence.SetBuffers(buffers.receive, buffers.transmit);
	SC_EQ(sequence.StartListen(), ResultStatus::ok);

	RecordingSink sink;
	int byteCount = 0;
	sink.onByte = [&sequence, &byteCount]() {
		byteCount++;
		if (byteCount == 2) {
			sequence.StopListen();
		}
	};

	SC_EQ(sequence.OnReadEvent(0, sink) == Sequence::Action::none, true);
	SC_EVENTS(sink.events, std::vector<Event>{ readMatch, WriteByte(0x40), WriteByte(0x41) });
}


// A stop inside a Read of the delivery ends it there: no later Read, and no Stop or EndTransfer (ruling 34).
void TestStopInsideDeliveryEndsIt() {
	Buffers buffers;
	Sequence sequence;
	sequence.SetBuffers(buffers.receive, buffers.transmit);
	SC_EQ(sequence.StartListen(), ResultStatus::ok);

	RecordingSink sink;
	SC_EQ(sequence.OnWriteEvent(0, sink) == Sequence::Action::prepareReceive, true);
	sink.onByte = [&sequence]() {
		sequence.StopListen();
	};

	buffers.receive = { 0x11, 0x22, 0x33 };
	SC_EQ(sequence.OnStoppedEvent(3, sink) == Sequence::Action::none, true);
	SC_EVENTS(sink.events, std::vector<Event>{ writeMatch, ReadByte(0x11) });
}


// A stop inside a Read of the write before a repeated START ends there: no later Read and no match for the read (ruling 34).
void TestStopInsideRepeatedStartDeliveryEndsIt() {
	Buffers buffers;
	Sequence sequence;
	sequence.SetBuffers(buffers.receive, buffers.transmit);
	SC_EQ(sequence.StartListen(), ResultStatus::ok);

	RecordingSink sink;
	SC_EQ(sequence.OnWriteEvent(0, sink) == Sequence::Action::prepareReceive, true);
	sink.onByte = [&sequence]() {
		sequence.StopListen();
	};

	buffers.receive = { 0xA1, 0xA2, 0x00 };
	SC_EQ(sequence.OnReadEvent(2, sink) == Sequence::Action::none, true);
	SC_EVENTS(sink.events, std::vector<Event>{ writeMatch, ReadByte(0xA1) });
}


// An error event after the stop calls nothing (ruling 34).
void TestErrorAfterStopCallsNothing() {
	Buffers buffers;
	Sequence sequence;
	sequence.SetBuffers(buffers.receive, buffers.transmit);
	SC_EQ(sequence.StartListen(), ResultStatus::ok);

	RecordingSink sink;
	SC_EQ(sequence.OnWriteEvent(0, sink) == Sequence::Action::prepareReceive, true);
	sequence.StopListen();
	SC_EQ(sequence.OnErrorEvent(true, sink) == Sequence::Action::none, true);
	SC_EVENTS(sink.events, std::vector<Event>{ writeMatch });
}

}


int main() {
	TestWriteThenStopDeliversBytesAfterStop();
	TestReadFillsTransmitThenStops();
	TestRepeatedStartEndsWriteWithoutStop();
	TestProbeWriteWithoutDataStopsEmpty();
	TestReceivePastBufferEndsWriteWithOverUnderRun();
	TestOverReadIsNotAnError();
	TestWriteHoldPreparesNothingUntilRelease();
	TestReadHoldFillsNothingUntilRelease();
	TestStopInCallbackArmsNothing();
	TestStopDuringHoldReleasesNothing();
	TestErrorDuringHoldEndsHoldWithoutReplay();
	TestStopWithoutHoldIsQuiet();
	TestReleaseWithoutHoldIsNoOp();
	TestHoldOutsideCallbackIsBusy();
	TestStartNeedsBothBuffers();
	TestSecondHoldInReplay();
	TestBuffersCannotChangeWhileListening();
	TestBusyWhileListenOrHold();
	TestStopBeforeArmPreparesNothing();
	TestReplayOfAnotherTaskMakesStopWait();
	TestStopInsideOwnReplayDoesNotWait();
	TestStopInsideFillEndsIt();
	TestStopInsideDeliveryEndsIt();
	TestStopInsideRepeatedStartDeliveryEndsIt();
	TestErrorAfterStopCallsNothing();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestTwisSlaveSequence: %d failure(s)\n", failureCount);
		return 1;
	}

	std::printf("TestTwisSlaveSequence: all checks passed\n");
	return 0;
}
