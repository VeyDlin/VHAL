#pragma once
// The receive queue of one UDP socket of the interface: a byte budget of ReceiveBytes that holds whole datagrams, each with the sender's address
// and port in front of its data. A record is 8 bytes of header (the address, the port and the data's length, all in network byte order) and
// the data. Push refuses a datagram that does not fit the bytes that are left, so a full queue drops the datagram and never a part of it.
//
// It is not PacketQueue. PacketQueue holds packets of one fixed slot size, so a byte budget would need slots sized to the largest datagram, and
// then a small datagram would take a whole slot. Here the records are as long as their data.
//
// Pop moves the records behind the first one down, so the queue is always one run of bytes from the start of its storage. The span of Front()
// is valid until the next Pop() or Clear().
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/AddressCodec.h>
#include <Utilities/Buffer/CopyBytes.h>
#include <Utilities/Data/ByteOrderCodec.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <span>


namespace TcpIp {


// The bytes of a record before its data: the sender's address (4), its port (2) and the length of its data (2).
inline constexpr std::size_t UdpRecordHeaderSize = 8U;

// The smallest budget that the queue can hold: one record of one byte of data.
inline constexpr std::size_t UdpMinimumReceiveBytes = UdpRecordHeaderSize + 1U;


template <std::size_t ReceiveBytes>
class UdpReceiveQueue {
private:
	std::array<uint8, ReceiveBytes> storage{};
	std::size_t used = 0U;


public:
	// Adds a datagram at the back. busy when the record does not fit in the bytes that are left, and messageTooLong when the data is longer than
	// a 16-bit length can hold.
	ResultStatus Push(const Endpoint& from, std::span<const uint8> data) {
		if (data.size() > 65535U) {
			return ResultStatus::messageTooLong;
		}

		std::size_t recordSize = UdpRecordHeaderSize + data.size();
		if (recordSize > ReceiveBytes - used) {
			return ResultStatus::busy;
		}

		std::span<uint8> record = std::span<uint8>(storage).subspan(used, recordSize);
		AddressCodec::PutIpv4Address(record, 0, from.address);
		ByteOrderCodec::Put<uint16, ByteOrder::big>(record, 4, from.port);
		ByteOrderCodec::Put<uint16, ByteOrder::big>(record, 6, static_cast<uint16>(data.size()));
		if (!data.empty()) {
			CopyBytes(record.data() + UdpRecordHeaderSize, data.data(), data.size());
		}

		used = used + recordSize;
		return ResultStatus::ok;
	}


	// The oldest datagram, in place: its sender and its data. empty when the queue holds nothing.
	ResultStatus Front(Endpoint& from, std::span<const uint8>& data) const {
		if (used == 0U) {
			return ResultStatus::empty;
		}

		std::span<const uint8> record = std::span<const uint8>(storage).first(used);
		from.address = AddressCodec::GetIpv4Address(record, 0);
		from.port = ByteOrderCodec::Get<uint16, ByteOrder::big>(record, 4);
		std::size_t length = ByteOrderCodec::Get<uint16, ByteOrder::big>(record, 6);
		data = record.subspan(UdpRecordHeaderSize, length);
		return ResultStatus::ok;
	}


	// Removes the oldest datagram. It does nothing when the queue holds nothing.
	void Pop() {
		if (used == 0U) {
			return;
		}

		std::size_t length = ByteOrderCodec::Get<uint16, ByteOrder::big>(std::span<const uint8>(storage).first(used), 6);
		std::size_t recordSize = UdpRecordHeaderSize + length;
		std::copy(storage.begin() + static_cast<std::ptrdiff_t>(recordSize), storage.begin() + static_cast<std::ptrdiff_t>(used), storage.begin());
		used = used - recordSize;
	}


	bool Empty() const {
		return used == 0U;
	}


	void Clear() {
		used = 0U;
	}
};


}
