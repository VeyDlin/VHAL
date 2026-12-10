#pragma once
#include <VHAL.h>
#include <array>
#include <cstddef>
#include <span>
#include <string_view>


// The WebSocket frame codec of RFC 6455 section 5. The client and the server side of a connection both use it. It holds no
// socket and no buffer of its own: a caller feeds the bytes it read to a Reader, and writes the bytes that EncodeHeader returns.
class WebSocketFrame {
public:
	// The opcodes of RFC 6455 5.2. Any other value in a header is a protocol error.
	enum class Opcode : uint8 {
		continuation = 0x0,
		text = 0x1,
		binary = 0x2,
		close = 0x8,
		ping = 0x9,
		pong = 0xA
	};


	// The largest header: 2 fixed bytes, an 8-byte length and the 4-byte masking key (RFC 6455 5.2).
	static constexpr size_t kMaxHeaderSize = 14;
	static constexpr size_t kMaskSize = 4;
	// Control frames carry at most 125 payload bytes and are never fragmented (RFC 6455 5.5).
	static constexpr size_t kMaxControlPayload = 125;


	struct Header {
		bool fin = false;
		Opcode opcode = Opcode::continuation;
		bool masked = false;
		uint64 payloadLength = 0;
		std::array<uint8, kMaskSize> mask{};
	};


	// Reads one frame header from a stream of bytes. Feed consumes header bytes only: it stops at the end of the header, so the
	// payload after it stays with the caller. The next Feed after a complete header starts the next header.
	// expectMasked is true for a server, which reads masked client frames (RFC 6455 5.1), and false for a client.
	// Every protocol error in a header is a close with code 1002, and the reader reports it as protocolError. The reader also
	// tracks whether a fragmented message is open, so a continuation without a start, or a new data frame in the middle of a
	// message, is a protocol error too.
	class Reader {
	public:
		enum class Status : uint8 {
			incomplete,
			complete,
			protocolError
		};


	private:
		static constexpr size_t kFixedSize = 2;

		bool expectMasked = false;
		Header header;
		std::array<uint8, kMaxHeaderSize> head{};
		size_t fill = 0;
		size_t needed = kFixedSize;
		size_t lengthBytes = 0;
		bool complete = false;
		bool messageInProgress = false;


	public:
		explicit Reader(bool expectMaskedValue) : expectMasked(expectMaskedValue) {
		}


		// Consumes bytes from data and returns how many were used. status is incomplete when more header bytes are needed,
		// complete when GetHeader() holds a header, and protocolError when the header breaks RFC 6455.
		size_t Feed(std::span<const uint8> data, Status& status) {
			if (complete) {
				Restart();
			}

			status = Status::incomplete;
			size_t used = 0;
			while (used < data.size()) {
				head[fill] = data[used];
				fill++;
				used++;

				if (fill == kFixedSize && !AcceptFixedBytes()) {
					status = Status::protocolError;
					return used;
				}

				if (lengthBytes > 0 && fill == kFixedSize + lengthBytes && !AcceptLengthBytes()) {
					status = Status::protocolError;
					return used;
				}

				if (fill == needed) {
					CompleteHeader();
					status = Status::complete;
					return used;
				}
			}

			return used;
		}


		// The header of the last complete Feed.
		const Header& GetHeader() const {
			return header;
		}


		// True between a non-final data frame and the final frame of its message.
		bool IsMessageInProgress() const {
			return messageInProgress;
		}


	private:
		void Restart() {
			fill = 0;
			needed = kFixedSize;
			lengthBytes = 0;
			complete = false;
		}


		static bool IsKnownOpcode(uint8 value) {
			return value == 0x0 || value == 0x1 || value == 0x2 || value == 0x8 || value == 0x9 || value == 0xA;
		}


		// Checks the first two bytes in the order of RFC 6455 5.2 and 5.5, then sets the length size and the bytes still needed.
		bool AcceptFixedBytes() {
			uint8 first = head[0];
			uint8 second = head[1];
			if ((first & 0x70) != 0) {
				return false;
			}

			bool masked = (second & 0x80) != 0;
			if (masked != expectMasked) {
				return false;
			}

			uint8 opcodeValue = first & 0x0F;
			if (!IsKnownOpcode(opcodeValue)) {
				return false;
			}

			bool fin = (first & 0x80) != 0;
			Opcode opcode = static_cast<Opcode>(opcodeValue);
			uint8 lengthField = second & 0x7F;
			if (IsControl(opcode)) {
				if (!fin || lengthField > kMaxControlPayload) {
					return false;
				}
			} else if (opcode == Opcode::continuation) {
				if (!messageInProgress) {
					return false;
				}
			} else if (messageInProgress) {
				return false;
			}

			header.fin = fin;
			header.opcode = opcode;
			header.masked = masked;
			lengthBytes = 0;
			if (lengthField == 126) {
				lengthBytes = 2;
			} else if (lengthField == 127) {
				lengthBytes = 8;
			} else {
				header.payloadLength = lengthField;
			}

			needed = kFixedSize + lengthBytes + (masked ? kMaskSize : 0);
			return true;
		}


		// RFC 6455 5.2: the length must use the shortest form that holds it, and the 64-bit most significant bit must be 0.
		bool AcceptLengthBytes() {
			uint64 value = 0;
			for (size_t i = 2; i < kFixedSize + lengthBytes; i++) {
				value = (value << 8) | head[i];
			}

			header.payloadLength = value;
			if (lengthBytes == 2) {
				return value >= 126;
			}

			return (head[2] & 0x80) == 0 && value > 0xFFFF;
		}


		void CompleteHeader() {
			if (header.masked) {
				for (size_t i = 0; i < kMaskSize; i++) {
					header.mask[i] = head[needed - kMaskSize + i];
				}
			}

			if (!IsControl(header.opcode)) {
				messageInProgress = !header.fin;
			}

			complete = true;
		}
	};


	// Incremental UTF-8 check (RFC 3629 ranges). It resumes across fragments and across socket reads, so invalid text is found early.
	struct Utf8Checker {
		uint8 needed = 0;
		uint8 lowest = 0x80;
		uint8 highest = 0xBF;


		bool Feed(uint8 byte) {
			if (needed == 0) {
				if (byte < 0x80) {
					return true;
				}

				if (byte >= 0xC2 && byte <= 0xDF) {
					needed = 1;
				} else if (byte == 0xE0) {
					needed = 2;
					lowest = 0xA0;
				} else if ((byte >= 0xE1 && byte <= 0xEC) || byte == 0xEE || byte == 0xEF) {
					needed = 2;
				} else if (byte == 0xED) {
					needed = 2;
					highest = 0x9F;
				} else if (byte == 0xF0) {
					needed = 3;
					lowest = 0x90;
				} else if (byte >= 0xF1 && byte <= 0xF3) {
					needed = 3;
				} else if (byte == 0xF4) {
					needed = 3;
					highest = 0x8F;
				} else {
					return false;
				}

				return true;
			}

			if (byte < lowest || byte > highest) {
				return false;
			}

			needed--;
			lowest = 0x80;
			highest = 0xBF;
			return true;
		}


		bool Complete() const {
			return needed == 0;
		}
	};


	// The length of a header for a payload of this size: 2, 4 or 10 bytes, plus the masking key when masked.
	static size_t GetHeaderSize(uint64 payloadLength, bool masked) {
		size_t lengthBytes = payloadLength < 126 ? 0 : (payloadLength <= 0xFFFF ? 2 : 8);
		return 2 + lengthBytes + (masked ? kMaskSize : 0);
	}


	// Writes a header to output and returns its size, or 0 when output is too small for it.
	static size_t EncodeHeader(std::span<uint8> output, const Header& header) {
		size_t size = GetHeaderSize(header.payloadLength, header.masked);
		if (output.size() < size) {
			return 0;
		}

		size_t lengthBytes = size - 2 - (header.masked ? kMaskSize : 0);
		uint8 lengthField = lengthBytes == 0 ? static_cast<uint8>(header.payloadLength) : (lengthBytes == 2 ? 126 : 127);
		output[0] = static_cast<uint8>((header.fin ? 0x80 : 0x00) | static_cast<uint8>(header.opcode));
		output[1] = static_cast<uint8>((header.masked ? 0x80 : 0x00) | lengthField);
		for (size_t i = 0; i < lengthBytes; i++) {
			output[2 + i] = static_cast<uint8>(header.payloadLength >> (8 * (lengthBytes - 1 - i)));
		}

		for (size_t i = 0; header.masked && i < kMaskSize; i++) {
			output[2 + lengthBytes + i] = header.mask[i];
		}

		return size;
	}


	// Masking is its own inverse (RFC 6455 5.3). offset is the payload position of data[0], so a payload can be masked in parts.
	static void ApplyMask(std::span<uint8> data, const std::array<uint8, kMaskSize>& mask, uint64 offset) {
		for (size_t i = 0; i < data.size(); i++) {
			data[i] = static_cast<uint8>(data[i] ^ mask[static_cast<size_t>((offset + i) % kMaskSize)]);
		}
	}


	static bool IsControl(Opcode opcode) {
		return static_cast<uint8>(opcode) >= 0x8;
	}


	// The close codes a peer may send (RFC 6455 7.4): the registered ones except 1004 to 1006 and 1015, and the private range.
	static bool IsSendableCloseCode(uint16 code) {
		return (code >= 1000 && code <= 1003) || (code >= 1007 && code <= 1014) || (code >= 3000 && code <= 4999);
	}


	static bool IsValidUtf8(std::string_view text) {
		Utf8Checker checker;
		for (char c : text) {
			if (!checker.Feed(static_cast<uint8>(c))) {
				return false;
			}
		}

		return checker.Complete();
	}
};
