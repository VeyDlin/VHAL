#pragma once
#include <Utilities/DataTypes.h>
#include <cstddef>
#include <span>


namespace TcpIp {


// The Internet checksum: the one's-complement sum of 16-bit words, complemented (RFC 1071 section 1). A word is two bytes, the first
// one in the high half (RFC 1071 section 2). Add feeds the bytes in pieces of any length: an odd piece leaves its last byte pending,
// and the next piece starts with that byte as the high half of a word, so the result does not depend on where the pieces are cut.
// Finish pads a pending byte with a zero byte on its right and returns the complement of the sum (RFC 1071 section 4.1). A message
// that carries its own checksum verifies when Finish over all of it, the checksum included, returns zero: the one's-complement sum of
// the message is then all ones (RFC 1071 section 1).
//
// Update is the incremental update of RFC 1624 section 3, eqn. 3: after one 16-bit word of a message changes, the new checksum follows
// from the old checksum and the old and new words, without the rest of the message. The TTL of an IPv4 header, which shares its word
// with the protocol, is the use it is made for. This is the form that RFC 1624 section 3 gives for the negative zero: the older form
// of RFC 1141 returns 0xFFFF where the correct value is 0x0000, and eqn. 3 does not (RFC 1624 section 3).
class InternetChecksum {
private:
	uint32 sum = 0U;
	uint8 pendingByte = 0U;
	bool hasPendingByte = false;


public:
	// Adds bytes to the sum, in order. The bytes may come in pieces of any length.
	void Add(std::span<const uint8> bytes) {
		std::size_t index = 0;
		if (hasPendingByte && !bytes.empty()) {
			AddWord(static_cast<uint16>((static_cast<uint16>(pendingByte) << 8U) | bytes[0]));
			hasPendingByte = false;
			index = 1;
		}

		while (index + 1 < bytes.size()) {
			AddWord(static_cast<uint16>((static_cast<uint16>(bytes[index]) << 8U) | bytes[index + 1]));
			index += 2;
		}

		if (index < bytes.size()) {
			pendingByte = bytes[index];
			hasPendingByte = true;
		}
	}


	// The checksum of the bytes added so far: the complement of their one's-complement sum.
	uint16 Finish() const {
		uint32 total = sum;
		if (hasPendingByte) {
			total += static_cast<uint32>(pendingByte) << 8U;
		}

		return static_cast<uint16>(~FoldOnes(total));
	}


	// The checksum of a message after one word of it changed from oldWord to newWord (RFC 1624 eqn. 3): HC' = ~(~HC + ~m + m').
	static uint16 Update(uint16 checksum, uint16 oldWord, uint16 newWord) {
		uint32 total = static_cast<uint32>(static_cast<uint16>(~checksum)) + static_cast<uint16>(~oldWord) + newWord;
		return static_cast<uint16>(~FoldOnes(total));
	}


private:
	// Adds one word and folds the carry back in, so the sum never grows past 17 bits however long the message is.
	void AddWord(uint16 word) {
		sum += word;
		sum = (sum & 0xFFFFU) + (sum >> 16U);
	}


	// Folds the carries above bit 15 back into the low 16 bits until none is left: the one's-complement sum of the value.
	static uint32 FoldOnes(uint32 value) {
		uint32 folded = value;
		while (folded > 0xFFFFU) {
			folded = (folded & 0xFFFFU) + (folded >> 16U);
		}

		return folded;
	}
};


}
