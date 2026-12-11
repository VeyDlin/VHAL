#pragma once
#include <Adapter/BLEAdapter.h>
#include <Protocols/VUB/LinkState.h>
#include <Protocols/VUB/LinkTraits.h>
#include <Protocols/VUB/Receiver.h>
#include <System/System.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>

namespace VUB {


// A byte-stream link over the GATT of a BLE peripheral. The bytes go out as notifications of a TX characteristic and come in as writes of an
// RX characteristic, at most 20 bytes each way: the ATT payload of the default MTU, and the nRF8001's limit. A write of TX is capped at the
// capacity of TX when that is smaller. The link does not name the service or the UUIDs: the caller registers the two characteristics in its
// GATT table and gives them to the link. The characteristics must outlive the link.
//
// The link is a stream, not framed and not reliable: a chunk that the receiver does not take is dropped, and the stack's CRC and
// retransmission recover it. It is full duplex, and it reports its state. The link is up while one central is connected and subscribed to
// TX. The central is the first one that connects: writes and subscriptions of any other connection are dropped. A disconnect ends the
// session, and the bytes received and not yet read are dropped with it.
//
// The write of RX runs in the BLE host task (on the nRF8001, in the task that calls the adapter's Process()). It copies the chunk into a ring of
// RxBufferBytes under a critical section, and it drops a chunk that does not fit whole, which the counter DroppedChunks() counts. Poll, which
// the stack's Process calls, reads the ring up to the receiver's room and feeds the receiver.
//
// Write notifies the bytes chunk by chunk, in order, and never blocks. When the adapter refuses a chunk with busy, Write stops there and
// returns the bytes it notified, so the stack keeps the rest and sends it on a later call. A chunk the adapter refuses with another error
// is returned as that error when no chunk of the call went out.
//
// The state is sampled in Poll, and the sink is told of a change only. A session that ends and starts again between two Polls, by a
// disconnect and a connect or by a re-subscription, is a fall and then a rise, because the session generation changed.
//
// MaxPacketBytes is the largest packet of the link, which is the stack's buffer for a packet of the framing above it.
template<std::size_t RxBufferBytes = 128, std::size_t MaxPacketBytes = 64>
class BleLink {
	static_assert(RxBufferBytes > 0, "the receive buffer of a BLE link holds at least one byte");
	static_assert(MaxPacketBytes > 0, "the largest packet of a BLE link is at least one byte");

public:
	static constexpr LinkTraits traits = LinkTraits().MaxPacket(MaxPacketBytes).FullDuplex().ReportsState().ConnectionIsPeer().Starts(Initiator::Either);


private:
	static constexpr std::size_t chunkBytes = 20;
	static constexpr std::size_t readChunkBytes = 32;

	BLEAdapter& ble;
	BLEAdapter::Characteristic& rxCharacteristic;
	BLEAdapter::Characteristic& txCharacteristic;
	BLEAdapter::EventListener listener;
	StateSink sink;
	std::array<uint8, RxBufferBytes> rxRing{};
	std::size_t rxHead = 0;
	std::size_t rxCount = 0;
	std::array<uint8, readChunkBytes> readBuffer{};
	volatile BLEAdapter::ConnectionHandle peer = BLEAdapter::invalidConnection;
	volatile bool subscribed = false;
	volatile uint32 sessionGeneration = 0;
	volatile uint32 droppedChunks = 0;
	bool reportedUp = false;
	uint32 seenGeneration = 0;


public:
	BleLink(BLEAdapter& bleAdapter, BLEAdapter::Characteristic& rx, BLEAdapter::Characteristic& tx) :
		ble(bleAdapter),
		rxCharacteristic(rx),
		txCharacteristic(tx) {
		rxCharacteristic.onWrite = [this](BLEAdapter::ConnectionHandle connection) {
			OnRxWritten(connection);
		};

		txCharacteristic.onSubscribe = [this](BLEAdapter::ConnectionHandle connection, bool notify, bool indicate) {
			OnSubscribe(connection, notify || indicate);
		};

		listener.onEvent = [this](BLEAdapter::Event event, BLEAdapter::ConnectionHandle connection) {
			OnEvent(event, connection);
		};

		ble.AddEventListener(listener);
	}


	// The adapter and the characteristics keep pointers to the callbacks, which capture this link, so they are cleared with it.
	// Destroy the link outside the BLE host task's dispatch: a listener that is still linked may run until the removal takes effect.
	~BleLink() {
		ble.RemoveEventListener(listener);
		rxCharacteristic.onWrite = nullptr;
		txCharacteristic.onSubscribe = nullptr;
	}


	// The callbacks capture this link, so it stays where it is.
	BleLink(const BleLink&) = delete;


	BleLink& operator=(const BleLink&) = delete;


	// The stack gives its state sink here. The link reports its state at once, so the stack knows it from the first Process.
	void SetStateSink(StateSink value) {
		sink = value;
		seenGeneration = sessionGeneration;
		reportedUp = IsUp();
		sink.Report(reportedUp);
	}


	// Samples the state, then feeds the receiver the bytes received, up to the receiver's room.
	void Poll(Receiver receiver) {
		SampleState();
		std::size_t room = receiver.Room();
		while (room > 0) {
			std::size_t wanted = room < readChunkBytes ? room : readChunkBytes;
			std::size_t got = TakeReceived(std::span<uint8>(readBuffer.data(), wanted));
			if (got == 0) {
				return;
			}

			receiver.Feed(std::span<const uint8>(readBuffer.data(), got));
			room = room - got;
		}
	}


	// Notifies the bytes in chunks, in order. Returns how many bytes it notified: fewer when the adapter refuses a chunk with busy, and 0
	// while the link is down. The stack keeps the rest.
	Result<std::size_t> Write(std::span<const uint8> bytes) {
		if (!IsUp()) {
			return static_cast<std::size_t>(0);
		}

		std::size_t limit = chunkBytes;
		if (txCharacteristic.GetCapacity() < limit) {
			limit = txCharacteristic.GetCapacity();
		}

		std::size_t total = 0;
		while (total < bytes.size() && limit > 0) {
			std::size_t take = bytes.size() - total;
			if (take > limit) {
				take = limit;
			}

			ResultStatus status = txCharacteristic.SetValue(bytes.data() + total, static_cast<uint16>(take));
			if (status == ResultStatus::ok) {
				status = ble.Notify(txCharacteristic);
			}

			if (status != ResultStatus::ok) {
				if (total > 0) {
					return total;
				}

				if (status == ResultStatus::busy) {
					return static_cast<std::size_t>(0);
				}

				return status;
			}

			total = total + take;
		}

		return total;
	}


	// The chunks of received bytes that the link dropped: a write that did not fit the ring, or came while the link was down.
	uint32 DroppedChunks() const {
		System::CriticalSection(true);
		uint32 dropped = droppedChunks;
		System::CriticalSection(false);
		return dropped;
	}


private:
	bool IsUp() const {
		return peer != BLEAdapter::invalidConnection && subscribed;
	}


	// Host task. A central that connects becomes the peer, and the first one only: a connection while another is the peer is ignored. The
	// session of the peer ends at its disconnect, and the bytes of the session are dropped.
	void OnEvent(BLEAdapter::Event event, BLEAdapter::ConnectionHandle connection) {
		if (event == BLEAdapter::Event::Connected) {
			if (peer != BLEAdapter::invalidConnection) {
				return;
			}

			peer = connection;
			subscribed = false;
			ClearReceived();
			sessionGeneration = sessionGeneration + 1;
		} else if (event == BLEAdapter::Event::Disconnected) {
			if (connection != peer) {
				return;
			}

			peer = BLEAdapter::invalidConnection;
			subscribed = false;
			ClearReceived();
			sessionGeneration = sessionGeneration + 1;
		}
	}


	// Host task. Only the peer's subscription counts, and each change starts a new session generation, so a re-subscription between two
	// Polls is a fall and then a rise.
	void OnSubscribe(BLEAdapter::ConnectionHandle connection, bool active) {
		if (connection != peer || subscribed == active) {
			return;
		}

		subscribed = active;
		sessionGeneration = sessionGeneration + 1;
	}


	// Host task. A chunk from the peer, while the link is up, goes into the ring whole or not at all.
	void OnRxWritten(BLEAdapter::ConnectionHandle connection) {
		uint16 length = rxCharacteristic.GetLength();
		const uint8 *value = rxCharacteristic.GetValue();

		System::CriticalSection(true);
		if (connection != peer || !subscribed || length > RxBufferBytes - rxCount) {
			droppedChunks = droppedChunks + 1;
		} else {
			for (std::size_t index = 0; index < length; index++) {
				rxRing[(rxHead + rxCount) % RxBufferBytes] = value[index];
				rxCount++;
			}
		}
		System::CriticalSection(false);
	}


	void ClearReceived() {
		System::CriticalSection(true);
		rxHead = 0;
		rxCount = 0;
		System::CriticalSection(false);
	}


	// Application task. Takes up to the size of the span from the ring and returns how many bytes it took.
	std::size_t TakeReceived(std::span<uint8> bytes) {
		System::CriticalSection(true);
		std::size_t count = rxCount < bytes.size() ? rxCount : bytes.size();
		for (std::size_t index = 0; index < count; index++) {
			bytes[index] = rxRing[(rxHead + index) % RxBufferBytes];
		}

		rxHead = (rxHead + count) % RxBufferBytes;
		rxCount = rxCount - count;
		System::CriticalSection(false);
		return count;
	}


	// A changed session generation ends the session the link was up in, so a fall is reported before the state is compared.
	void SampleState() {
		uint32 generation = sessionGeneration;
		bool up = IsUp();
		if (generation != seenGeneration) {
			seenGeneration = generation;
			if (reportedUp) {
				reportedUp = false;
				sink.Report(false);
			}
		}

		if (up != reportedUp) {
			reportedUp = up;
			sink.Report(up);
		}
	}
};

}
