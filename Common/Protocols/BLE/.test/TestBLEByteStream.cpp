#include <VHAL.h>
#include <VhalCheck.h>
#include "FakeBLEAdapter.h"
#include <Protocols/BLE/ByteStreamService.h>

#include <array>
#include <cstddef>
#include <vector>


// Host tests of the byte stream: the UUIDs, the chunks of a write at each MTU, the smallest MTU of several peers, the receive ring and
// its overflow. The expected chunks are the bytes of the test's own sequence, cut at the sizes the ATT header allows (MTU less 3).


namespace {


using Stream = ByteStreamService<16>;


// The bytes 0, 1, 2, ... of a sequence of the given length, so a chunk can be checked by its first byte.
std::vector<uint8> Sequence(std::size_t length) {
	std::vector<uint8> result(length);
	for (std::size_t index = 0; index < length; index++) {
		result[index] = static_cast<uint8>(index);
	}

	return result;
}


// The value of notification number index, as a vector.
std::vector<uint8> NotificationValue(const FakeBLEAdapter& ble, std::size_t index) {
	return ble.notifications[index].value;
}


// The service and its two characteristics carry the de facto UART UUIDs, byte for byte.
void TestUuidsAreTheUartService() {
	const std::array<uint8, 16> service = { 0x6E, 0x40, 0x00, 0x01, 0xB5, 0xA3, 0xF3, 0x93, 0xE0, 0xA9, 0xE5, 0x0E, 0x24, 0xDC, 0xCA, 0x9E };
	const std::array<uint8, 16> receive = { 0x6E, 0x40, 0x00, 0x02, 0xB5, 0xA3, 0xF3, 0x93, 0xE0, 0xA9, 0xE5, 0x0E, 0x24, 0xDC, 0xCA, 0x9E };
	const std::array<uint8, 16> transmit = { 0x6E, 0x40, 0x00, 0x03, 0xB5, 0xA3, 0xF3, 0x93, 0xE0, 0xA9, 0xE5, 0x0E, 0x24, 0xDC, 0xCA, 0x9E };

	VHAL_CHECK(SameBytes(std::span<const uint8>(Stream::serviceUuid.bytes), service));
	VHAL_CHECK(Stream::serviceUuid.size == 16);
	VHAL_CHECK(SameBytes(std::span<const uint8>(Stream::receiveUuid.bytes), receive));
	VHAL_CHECK(SameBytes(std::span<const uint8>(Stream::transmitUuid.bytes), transmit));
}


// The receive characteristic takes write and write without response, and the transmit characteristic notifies only.
void TestCharacteristicProperties() {
	FakeBLEAdapter ble;
	Stream stream(ble);
	VHAL_CHECK(stream.Register() == ResultStatus::ok);

	BLEAdapter::Service *service = ble.FindService(Stream::serviceUuid);
	VHAL_CHECK(service != nullptr);

	BLEAdapter::Characteristic *receive = ble.FindCharacteristic(Stream::receiveUuid);
	VHAL_CHECK(receive != nullptr);
	if (receive != nullptr) {
		VHAL_CHECK(receive->properties.write);
		VHAL_CHECK(receive->properties.writeWithoutResponse);
		VHAL_CHECK(!receive->properties.notify);
		VHAL_CHECK(!receive->properties.read);
		VHAL_CHECK(receive->GetCapacity() == 244);
	}

	BLEAdapter::Characteristic *transmit = ble.FindCharacteristic(Stream::transmitUuid);
	VHAL_CHECK(transmit != nullptr);
	if (transmit != nullptr) {
		VHAL_CHECK(transmit->properties.notify);
		VHAL_CHECK(!transmit->properties.write);
		VHAL_CHECK(!transmit->properties.writeWithoutResponse);
	}
}


// Before any MtuChanged event the chunk is 20 bytes. Fifty bytes go out as 20, 20 and 10, each a notification of its own.
void TestChunkingAtDefaultMtu() {
	FakeBLEAdapter ble;
	Stream stream(ble);
	ble.SetStarted(true);
	stream.OnEvent(BLEAdapter::Event::Connected, 1);

	VHAL_CHECK(stream.GetChunkSize() == 20);
	std::vector<uint8> data = Sequence(50);
	VHAL_CHECK(stream.Write(data) == 50);

	VHAL_CHECK(ble.notifications.size() == 3);
	if (ble.notifications.size() == 3) {
		VHAL_CHECK(NotificationValue(ble, 0).size() == 20);
		VHAL_CHECK(NotificationValue(ble, 0).front() == 0);
		VHAL_CHECK(NotificationValue(ble, 0).back() == 19);
		VHAL_CHECK(NotificationValue(ble, 1).size() == 20);
		VHAL_CHECK(NotificationValue(ble, 1).front() == 20);
		VHAL_CHECK(NotificationValue(ble, 1).back() == 39);
		VHAL_CHECK(NotificationValue(ble, 2).size() == 10);
		VHAL_CHECK(NotificationValue(ble, 2).front() == 40);
		VHAL_CHECK(NotificationValue(ble, 2).back() == 49);
	}
}


// MTU 247 makes the chunk 244 bytes. A write of 300 bytes is one of 244 and one of 56.
void TestChunkingAtMtu247() {
	FakeBLEAdapter ble;
	Stream stream(ble);
	ble.SetStarted(true);
	ble.mtu = 247;
	stream.OnEvent(BLEAdapter::Event::Connected, 1);
	stream.OnEvent(BLEAdapter::Event::MtuChanged, 1);

	VHAL_CHECK(stream.GetChunkSize() == 244);
	std::vector<uint8> data = Sequence(300);
	VHAL_CHECK(stream.Write(data) == 300);

	VHAL_CHECK(ble.notifications.size() == 2);
	if (ble.notifications.size() == 2) {
		VHAL_CHECK(NotificationValue(ble, 0).size() == 244);
		VHAL_CHECK(NotificationValue(ble, 1).size() == 56);
		VHAL_CHECK(NotificationValue(ble, 1).front() == 244);
		VHAL_CHECK(NotificationValue(ble, 1).back() == static_cast<uint8>(299 & 0xFF));
	}
}


// A chunk is the value at the time of its notification: the stream sets each chunk before it notifies, so the chunks do not mix.
void TestEachNotificationCarriesItsOwnChunk() {
	FakeBLEAdapter ble;
	Stream stream(ble);
	ble.SetStarted(true);
	ble.mtu = 23;
	stream.OnEvent(BLEAdapter::Event::Connected, 1);
	stream.OnEvent(BLEAdapter::Event::MtuChanged, 1);

	std::vector<uint8> data = Sequence(21);
	VHAL_CHECK(stream.Write(data) == 21);
	VHAL_CHECK(ble.notifications.size() == 2);
	if (ble.notifications.size() == 2) {
		VHAL_CHECK(NotificationValue(ble, 0).front() == 0);
		VHAL_CHECK(NotificationValue(ble, 1).front() == 20);
		VHAL_CHECK(NotificationValue(ble, 1).size() == 1);
	}
}


// Two peers: the chunk follows the smaller MTU, so a 23-byte peer is not sent 244 bytes. When that peer leaves, the chunk grows again.
void TestChunkFollowsSmallestMtuOfPeers() {
	FakeBLEAdapter ble;
	Stream stream(ble);
	ble.SetStarted(true);

	ble.mtu = 247;
	stream.OnEvent(BLEAdapter::Event::Connected, 1);
	stream.OnEvent(BLEAdapter::Event::MtuChanged, 1);
	VHAL_CHECK(stream.GetChunkSize() == 244);

	ble.mtu = 23;
	stream.OnEvent(BLEAdapter::Event::Connected, 2);
	VHAL_CHECK(stream.GetChunkSize() == 20);

	stream.OnEvent(BLEAdapter::Event::Disconnected, 2);
	VHAL_CHECK(stream.GetChunkSize() == 244);
}


// A stack that refuses the second notification stops the write: the first chunk is taken, and the count says so.
void TestWriteStopsAtRefusedChunk() {
	FakeBLEAdapter ble;
	Stream stream(ble);
	ble.SetStarted(true);
	stream.OnEvent(BLEAdapter::Event::Connected, 1);

	ble.failNotifyCall = ble.notifyCalls + 2;
	std::vector<uint8> data = Sequence(50);
	VHAL_CHECK(stream.Write(data) == 20);
	VHAL_CHECK(ble.notifications.size() == 1);
}


// Before the radio starts the stack refuses every notification, so a write takes nothing.
void TestWriteBeforeStartTakesNothing() {
	FakeBLEAdapter ble;
	Stream stream(ble);
	stream.OnEvent(BLEAdapter::Event::Connected, 1);

	std::vector<uint8> data = Sequence(10);
	VHAL_CHECK(stream.Write(data) == 0);
	VHAL_CHECK(ble.notifications.empty());
}


// A write from the peer goes into the ring, the callback gets its count, and Read() takes the bytes back in order.
void TestReceiveAndRead() {
	FakeBLEAdapter ble;
	Stream stream(ble);
	stream.Register();

	std::vector<std::size_t> counts;
	stream.onReceive = [&counts](std::size_t count) {
		counts.push_back(count);
	};

	BLEAdapter::Characteristic *receive = ble.FindCharacteristic(Stream::receiveUuid);
	VHAL_CHECK(receive != nullptr);
	if (receive == nullptr) {
		return;
	}

	const std::array<uint8, 3> written = { 1, 2, 3 };
	VHAL_CHECK(ble.RemoteWrite(*receive, written, 1) == ResultStatus::ok);
	VHAL_CHECK(stream.GetAvailable() == 3);
	VHAL_CHECK(counts.size() == 1);
	if (!counts.empty()) {
		VHAL_CHECK(counts[0] == 3);
	}

	std::array<uint8, 8> out = {};
	VHAL_CHECK(stream.Read(out) == 3);
	const std::array<uint8, 3> expected = { 1, 2, 3 };
	VHAL_CHECK(SameBytes(std::span<const uint8>(out).first(3), expected));
	VHAL_CHECK(stream.GetAvailable() == 0);
	VHAL_CHECK(stream.GetDroppedCount() == 0);
}


// A ring of 16 holds 16 bytes. A write of 12 and a write of 10 keep 16 and drop 6, the callback gets the 4 that fit, and the
// dropped count says how many were lost.
void TestRingOverflowDropsAndCounts() {
	FakeBLEAdapter ble;
	Stream stream(ble);
	stream.Register();

	std::vector<std::size_t> counts;
	stream.onReceive = [&counts](std::size_t count) {
		counts.push_back(count);
	};

	BLEAdapter::Characteristic *receive = ble.FindCharacteristic(Stream::receiveUuid);
	VHAL_CHECK(receive != nullptr);
	if (receive == nullptr) {
		return;
	}

	std::vector<uint8> first = Sequence(12);
	std::vector<uint8> second(10, 0xEE);
	VHAL_CHECK(ble.RemoteWrite(*receive, first, 1) == ResultStatus::ok);
	VHAL_CHECK(ble.RemoteWrite(*receive, second, 1) == ResultStatus::ok);

	VHAL_CHECK(stream.GetAvailable() == 16);
	VHAL_CHECK(stream.GetDroppedCount() == 6);
	VHAL_CHECK(counts.size() == 2);
	if (counts.size() == 2) {
		VHAL_CHECK(counts[0] == 12);
		VHAL_CHECK(counts[1] == 4);
	}

	std::array<uint8, 16> out = {};
	VHAL_CHECK(stream.Read(out) == 16);
	const std::array<uint8, 16> expected = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 0xEE, 0xEE, 0xEE, 0xEE };
	VHAL_CHECK(SameBytes(out, expected));
}


// A ring that is full drops a write entirely, and calls no callback for it.
void TestFullRingCallsNoCallback() {
	FakeBLEAdapter ble;
	Stream stream(ble);
	stream.Register();

	std::size_t calls = 0;
	stream.onReceive = [&calls](std::size_t) {
		calls++;
	};

	BLEAdapter::Characteristic *receive = ble.FindCharacteristic(Stream::receiveUuid);
	VHAL_CHECK(receive != nullptr);
	if (receive == nullptr) {
		return;
	}

	std::vector<uint8> full = Sequence(16);
	VHAL_CHECK(ble.RemoteWrite(*receive, full, 1) == ResultStatus::ok);
	VHAL_CHECK(calls == 1);

	std::vector<uint8> extra = Sequence(4);
	VHAL_CHECK(ble.RemoteWrite(*receive, extra, 1) == ResultStatus::ok);
	VHAL_CHECK(calls == 1);
	VHAL_CHECK(stream.GetDroppedCount() == 4);
}


// A write longer than the receive characteristic (244 bytes) is refused by the stack, so it is not stored and the ring is not touched.
void TestOversizedWriteIsRefused() {
	FakeBLEAdapter ble;
	Stream stream(ble);
	stream.Register();

	BLEAdapter::Characteristic *receive = ble.FindCharacteristic(Stream::receiveUuid);
	VHAL_CHECK(receive != nullptr);
	if (receive == nullptr) {
		return;
	}

	std::vector<uint8> tooLong = Sequence(245);
	VHAL_CHECK(ble.RemoteWrite(*receive, tooLong, 1) == ResultStatus::outOfRange);
	VHAL_CHECK(stream.GetAvailable() == 0);
	VHAL_CHECK(stream.GetDroppedCount() == 0);
}


}


int main() {
	TestUuidsAreTheUartService();
	TestCharacteristicProperties();
	TestChunkingAtDefaultMtu();
	TestChunkingAtMtu247();
	TestEachNotificationCarriesItsOwnChunk();
	TestChunkFollowsSmallestMtuOfPeers();
	TestWriteStopsAtRefusedChunk();
	TestWriteBeforeStartTakesNothing();
	TestReceiveAndRead();
	TestRingOverflowDropsAndCounts();
	TestFullRingCallsNoCallback();
	TestOversizedWriteIsRefused();

	return VhalCheck::Finish("TestBLEByteStream");
}
