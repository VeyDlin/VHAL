#pragma once
#include <Protocols/VUB/Blocks.h>
#include <Protocols/VUB/Meta.h>
#include <Utilities/CompileTime/Require.h>
#include <Utilities/Buffer/CopyBytes.h>
#include <Utilities/Data/ByteConverter.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>

namespace VUB {


// Length-prefixed framing: a sync byte A5, the payload length (Width bytes, 1 or 2, little-endian), a header check byte, then the payload.
// The check byte makes the sum of the sync, the length and itself 00 modulo 256.
//
// A receiver that lost a byte of the header finds a header whose check fails. It drops the sync byte of that header, reads the bytes
// after it again, and looks for a sync byte among them, so it slides one byte at a time until a good header comes. The payload has no
// check: a lost payload byte makes the frame come out short or long, and the bytes of the next frame are taken as payload. The framing
// then resynchronises at the first good header after them. The integrity of the payload is a CRC transform's job.
//
// A header whose length is larger than the receive buffer is refused as a header: its sync byte is dropped, and the bytes after it are
// read again. So a false header costs no payload bytes when its length is over the buffer. A false header with a length the buffer holds
// swallows up to that many bytes before the framing finds the next sync. The framing needs a byte stream that keeps its order: under
// reordered bytes the count of payload bytes is wrong, and it does not recover.
//
// Width is a template argument, not an option of the Step, because it changes Growth, and Growth is a constant of the type. With one
// byte, a packet must be at most 255 bytes long: a packet bound over 255 is a compile error, through Growth.
//
// The wire format is in the wiki page of this header. RAM: the header window (Width + 2 bytes), a count, the expected length and flags.
template<std::size_t Width>
struct LengthPrefix {
	static_assert(Width == 1 || Width == 2, "the length prefix is 1 or 2 bytes");


	static constexpr bool usesTime = false;
	static constexpr uint8 Sync = 0xA5;
	static constexpr std::size_t HeaderBytes = Width + 2;


	std::array<uint8, HeaderBytes> window{};
	std::size_t have = 0;
	std::size_t expected = 0;
	std::size_t count = 0;
	bool inPayload = false;


	// The header: sync, length and check. It does not depend on the length of the payload.
	static constexpr std::size_t Growth(std::size_t length) {
		Require<"VUB: a one byte length holds packets of 255 bytes at most: use VUB::LengthPrefix<2> for a longer packet">(
			Width == 2 || length <= 255);
		return HeaderBytes;
	}


	Result<std::size_t> Frame(const Meta&, std::span<const uint8> in, std::span<uint8> out) {
		if (in.empty()) {
			return ResultStatus::invalidParameter;
		}

		if (in.size() > MaxLength() || out.size() < HeaderBytes + in.size()) {
			return ResultStatus::messageTooLong;
		}

		out[0] = Sync;
		ByteConverter::Put<Width, ByteOrder::little>(out, 1, in.size());
		uint8 sum = Sync;
		for (std::size_t index = 0; index < Width; index++) {
			sum = static_cast<uint8>(sum + out[1 + index]);
		}

		out[HeaderBytes - 1] = static_cast<uint8>(0 - sum);
		CopyBytes(out.data() + HeaderBytes, in.data(), in.size());

		return HeaderBytes + in.size();
	}


	// Takes one received byte. Outside a payload the byte goes into the header window, which is checked each time it fills; inside a
	// payload it is stored, and the packet is complete when the length is reached. The length of a header is checked against the size of
	// out, the receive buffer, when the header is read: a header longer than that is refused as a header, and counts as too long.
	FrameStatus Push(uint8 byte, std::span<uint8> out, std::size_t& length) {
		if (inPayload) {
			if (count < out.size()) {
				out[count] = byte;
			}

			count++;
			if (count < expected) {
				return FrameStatus::pending;
			}

			inPayload = false;
			length = expected;
			return FrameStatus::packet;
		}

		window[have] = byte;
		have++;
		return Scan(out.size()) ? FrameStatus::tooLong : FrameStatus::pending;
	}


	// Takes received bytes from the front of bytes, in order, and returns how many it took. A byte outside a payload goes through the byte
	// form, so a header is read and checked as it is. Inside a payload the run up to the end of the payload is copied in one block. The
	// call stops after the byte that ends a packet or that refuses a header, and state is its status (packet or tooLong); when every byte
	// is taken, state is pending. The packet is in out until the next call, so the caller gives it on before it passes the rest.
	std::size_t Push(std::span<const uint8> bytes, std::span<uint8> out, std::size_t& length, FrameStatus& state) {
		std::size_t taken = 0;
		state = FrameStatus::pending;
		while (taken < bytes.size()) {
			if (!inPayload) {
				state = Push(bytes[taken], out, length);
				taken++;
				if (state != FrameStatus::pending) {
					return taken;
				}
			} else {
				std::size_t remaining = expected - count;
				std::size_t available = bytes.size() - taken;
				std::size_t run = available < remaining ? available : remaining;
				std::size_t stored = 0;
				if (count < out.size()) {
					std::size_t room = out.size() - count;
					stored = room < run ? room : run;
				}

				CopyBytes(out.data() + count, bytes.data() + taken, stored);
				count += run;
				taken += run;
				if (count == expected) {
					inPayload = false;
					length = expected;
					state = FrameStatus::packet;
					return taken;
				}
			}
		}

		return taken;
	}


	// Drops a partial frame. The stack calls it when the link changes state.
	void Reset() {
		have = 0;
		inPayload = false;
		count = 0;
	}


private:
	static constexpr std::size_t MaxLength() {
		return Width == 1 ? 255 : 65535;
	}


	// Looks at the window until it holds a good header, or it needs more bytes. A window that does not start with the sync drops its
	// first byte; so does a window whose header check fails, and a good header whose length is over limit. The call returns true when it
	// refused a good header for its length.
	bool Scan(std::size_t limit) {
		bool refused = false;
		while (have > 0) {
			if (window[0] != Sync) {
				Shift();
				continue;
			}

			if (have < HeaderBytes) {
				return refused;
			}

			if (!HeaderValid()) {
				Shift();
				continue;
			}

			expected = static_cast<std::size_t>(ByteConverter::Get<Width, ByteOrder::little>(window.data(), 1));

			if (expected > limit) {
				refused = true;
				Shift();
				continue;
			}

			have = 0;
			inPayload = true;
			count = 0;
			return refused;
		}

		return refused;
	}


	// Whether the window holds a whole header: the sum of its bytes is 00 modulo 256, and the length is not zero.
	bool HeaderValid() const {
		uint8 sum = 0;
		for (std::size_t index = 0; index < HeaderBytes; index++) {
			sum = static_cast<uint8>(sum + window[index]);
		}

		bool zeroLength = true;
		for (std::size_t index = 0; index < Width; index++) {
			zeroLength = zeroLength && window[1 + index] == 0;
		}

		return sum == 0 && !zeroLength;
	}


	// Drops the first byte of the window.
	void Shift() {
		for (std::size_t index = 1; index < have; index++) {
			window[index - 1] = window[index];
		}

		have--;
	}
};

}
