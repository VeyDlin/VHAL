#pragma once
#include <Adapter/BLEAdapter.h>
#include <Utilities/Buffer/RingBuffer.h>
#include <Utilities/Callback/Function.h>
#include <algorithm>
#include <cstddef>
#include <span>


// A byte stream on the de facto UART service (6E400001-B5A3-F393-E0A9-E50E24DCCA9E, as the Nordic UART service): a receive
// characteristic (6E400002) that the peer writes with or without a response, and a transmit characteristic (6E400003) that the device
// notifies. The received bytes go into a ring of ReceiveCapacity bytes that the caller sizes. MaxValueSize is the largest write the
// receive characteristic takes and the largest chunk Write() sends; 244 is the payload of an MTU of 247.
//
// Write() sends the bytes in chunks of the smallest MTU of the connected peers less the 3-byte ATT header. The MTUs come from the
// events: forward every BLEAdapter::Event to OnEvent(), because the adapter has one event callback. Until a peer reports its MTU, its
// chunk is 20 bytes, the default of an MTU of 23. Write() returns how many bytes were taken; a notification the stack refuses stops it.
//
// Receive is best effort. A write is acknowledged when it arrives, so the stream cannot slow the peer down: bytes that do not fit in the
// ring are dropped and counted, and the caller reads the count with GetDroppedCount(). The ring is the protection, so size it for the
// largest burst the caller can take between two Read() calls.
//
// The receive callback runs in the BLE host task. Do not block in it.
template<uint16 ReceiveCapacity, uint16 MaxValueSize = 244>
class ByteStreamService {
	static_assert(ReceiveCapacity > 0, "ByteStreamService: the receive ring needs at least one byte");
	static_assert(MaxValueSize > 0, "ByteStreamService: a value needs at least one byte");

public:
	static constexpr BLEAdapter::Uuid serviceUuid = BLEAdapter::Uuid::FromString("6E400001-B5A3-F393-E0A9-E50E24DCCA9E");
	static constexpr BLEAdapter::Uuid receiveUuid = BLEAdapter::Uuid::FromString("6E400002-B5A3-F393-E0A9-E50E24DCCA9E");
	static constexpr BLEAdapter::Uuid transmitUuid = BLEAdapter::Uuid::FromString("6E400003-B5A3-F393-E0A9-E50E24DCCA9E");

	static constexpr uint16 defaultMtu = 23;
	static constexpr uint16 attributeHeaderSize = 3;

	// The connections whose MTU is tracked. A connection beyond them makes the chunk the default for the rest of the run.
	static constexpr uint8 maxTrackedConnections = 4;

	// Called with the number of bytes that a write added to the ring.
	Callback::Function<void(std::size_t count)> onReceive;


private:
	struct ConnectionMtu {
		BLEAdapter::ConnectionHandle connection = BLEAdapter::invalidConnection;
		uint16 mtu = defaultMtu;
		bool used = false;
	};


	BLEAdapter& ble;
	BLEAdapter::Service service;
	BLEAdapter::CharacteristicStatic<MaxValueSize> receive;
	BLEAdapter::CharacteristicStatic<MaxValueSize> transmit;
	RingBuffer<uint8, ReceiveCapacity> ring;
	uint32 droppedCount = 0;
	ConnectionMtu connections[maxTrackedConnections];
	bool overflowed = false;


public:
	explicit ByteStreamService(BLEAdapter& adapter)
		: ble(adapter),
		service(serviceUuid),
		receive(receiveUuid, BLEAdapter::Properties{ .write = true, .writeWithoutResponse = true }),
		transmit(transmitUuid, BLEAdapter::Properties{ .notify = true }) {
		service.AddCharacteristic(receive);
		service.AddCharacteristic(transmit);

		// The write callback holds this object, so the object must not be copied or moved.
		receive.onWrite = [this](BLEAdapter::ConnectionHandle) {
			OnWriteReceived();
		};
	}


	ByteStreamService(const ByteStreamService&) = delete;
	ByteStreamService& operator=(const ByteStreamService&) = delete;


	// Adds the service to the table. A second call does nothing, and a started radio returns busy.
	ResultStatus Register() {
		return ble.AddService(service);
	}


	// Forwards a connection event of the adapter. Connected starts the MTU of a connection at the default, MtuChanged reads it, and
	// Disconnected stops tracking it. Other events are ignored.
	void OnEvent(BLEAdapter::Event event, BLEAdapter::ConnectionHandle connection) {
		if (event == BLEAdapter::Event::Connected) {
			TrackConnection(connection);
		}

		if (event == BLEAdapter::Event::MtuChanged) {
			ConnectionMtu* entry = Find(connection);
			if (entry != nullptr) {
				Result<uint16> mtu = ble.GetMtu(connection);
				if (mtu) {
					entry->mtu = *mtu;
				}
			}
		}

		if (event == BLEAdapter::Event::Disconnected) {
			ConnectionMtu* entry = Find(connection);
			if (entry != nullptr) {
				entry->used = false;
			}
		}
	}


	// Sends the bytes in chunks, each a notification of the transmit characteristic. Returns how many bytes were taken: the call
	// stops at the first chunk that the stack refuses, so a short count means the rest was not sent.
	std::size_t Write(std::span<const uint8> data) {
		std::size_t taken = 0;
		while (taken < data.size()) {
			std::size_t chunk = std::min(GetChunkSize(), data.size() - taken);
			if (transmit.SetValue(data.data() + taken, static_cast<uint16>(chunk)) != ResultStatus::ok) {
				break;
			}

			if (ble.Notify(transmit) != ResultStatus::ok) {
				break;
			}

			taken += chunk;
		}

		return taken;
	}


	// Copies up to out.size() received bytes out of the ring, and returns how many were copied.
	std::size_t Read(std::span<uint8> out) {
		return ring.Pop(out);
	}


	std::size_t GetAvailable() const {
		return ring.Size();
	}


	// The bytes that writes from the peer did not fit into the ring, since the stream started.
	uint32 GetDroppedCount() const {
		return droppedCount;
	}


	// The number of bytes in one notification: the smallest MTU of the tracked connections less the ATT header, and at most MaxValueSize.
	std::size_t GetChunkSize() const {
		std::size_t chunk = static_cast<std::size_t>(defaultMtu - attributeHeaderSize);
		if (!overflowed) {
			bool anyConnection = false;
			uint16 smallestMtu = 0;
			for (const ConnectionMtu& entry : connections) {
				if (entry.used && (!anyConnection || entry.mtu < smallestMtu)) {
					smallestMtu = entry.mtu;
				}

				if (entry.used) {
					anyConnection = true;
				}
			}

			if (anyConnection) {
				chunk = static_cast<std::size_t>(smallestMtu - attributeHeaderSize);
			}
		}

		return std::min<std::size_t>(chunk, MaxValueSize);
	}


private:
	// Runs in the host task after a write of the receive characteristic. The bytes are in its storage until the next write.
	void OnWriteReceived() {
		std::span<const uint8> data(receive.GetValue(), receive.GetLength());
		std::size_t pushed = ring.Push(data);
		droppedCount += static_cast<uint32>(data.size() - pushed);
		if (pushed > 0 && onReceive != nullptr) {
			onReceive(pushed);
		}
	}


	void TrackConnection(BLEAdapter::ConnectionHandle connection) {
		for (ConnectionMtu& entry : connections) {
			if (!entry.used) {
				entry.connection = connection;
				entry.mtu = defaultMtu;
				entry.used = true;
				return;
			}
		}

		// The table is full and this connection is not in it. Its MTU is unknown, so the stream keeps the default chunk.
		overflowed = true;
	}


	ConnectionMtu* Find(BLEAdapter::ConnectionHandle connection) {
		for (ConnectionMtu& entry : connections) {
			if (entry.used && entry.connection == connection) {
				return &entry;
			}
		}

		return nullptr;
	}
};
