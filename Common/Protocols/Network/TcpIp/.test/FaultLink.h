#pragma once
// An EthernetLink around another one, with seeded faults in both directions, for the tests of the TCP/IP stack. Per direction, a chance in
// 1000 for each of four faults: a loss, a duplicate, a reorder and one flipped bit behind the 14-byte Ethernet header. The random source is
// a xorshift generator from a seed, so the same seed, rates and frames give the same faults. Each fault that fires is counted.
//
// Send. SendFrame() copies the frame, applies the faults and hands the result to the wrapped link. A lost frame returns ok, as a frame lost
// on the wire does. A reordered frame is held and sent after the next frame. The hold accepts the frame, so SendFrame() returns ok for it
// without asking the wrapped link: a refusal can only come when the held frame is sent, and it is not returned to the caller of that call.
// A held frame that the wrapped link refuses stays held, and the next Poll() or SendFrame() that the link takes sends it. When no next
// frame comes, Poll() sends it: the first Poll() only marks it as waited for, the next one sends it. A refusal of the wrapped link for any
// other frame is returned as it is. A duplicate or a bit flip is counted when the wrapped link takes the frame that carries it, and a
// reordered frame is counted when it is held, with its bit flip if it has one.
//
// Receive. PeekFrame() takes the frames of the wrapped link into copies of its own, applies the faults, and gives the copies out in order.
// A reordered frame comes out after the next one. When no next frame has arrived, the first PeekFrame() that finds nothing marks the held
// frame as waited for, and the next PeekFrame() gives it out. The copies follow the contract of EthernetLink: one outstanding view, and
// ReleaseFrame() takes it back.
//
// The link does not change the addresses, the MTU or the link state of the wrapped one: those calls pass through.
#include <Protocols/Network/EthernetLink.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <span>


// The chances of the faults in one direction, each in 1000 frames: 1000 fires on every frame, 0 never.
struct FaultRates {
	uint16 loss = 0U;
	uint16 duplicate = 0U;
	uint16 reorder = 0U;
	uint16 bitFlip = 0U;
};


// The number of times each fault fired in one direction.
struct FaultCounts {
	uint32 lost = 0U;
	uint32 duplicated = 0U;
	uint32 reordered = 0U;
	uint32 flipped = 0U;
};


class FaultLink : public EthernetLink {
public:
	static constexpr uint16 perThousand = 1000U;
	static constexpr std::size_t readySlots = 4U;


private:
	struct Slot {
		std::array<uint8, EthernetLink::MaxFrameSize> bytes{};
		std::size_t length = 0U;
	};


	EthernetLink& wrapped;
	uint32 state;
	FaultRates sendRates{};
	FaultRates receiveRates{};
	FaultCounts sendCounts{};
	FaultCounts receiveCounts{};
	Slot sendHeld{};
	bool sendHeldValid = false;
	bool sendHeldWaited = false;
	std::array<Slot, readySlots> ready{};
	std::size_t readyHead = 0U;
	std::size_t readyCount = 0U;
	bool readyOutstanding = false;
	Slot receiveHeld{};
	bool receiveHeldValid = false;
	bool receiveHeldWaited = false;


public:
	// The seed of zero is taken as one, since a xorshift generator of zero stays at zero.
	FaultLink(EthernetLink& inner, uint32 seed) : wrapped(inner), state(seed == 0U ? 1U : seed) {
	}


	void SetSendRates(FaultRates rates) {
		sendRates = rates;
	}


	void SetReceiveRates(FaultRates rates) {
		receiveRates = rates;
	}


	FaultCounts GetSendCounts() const {
		return sendCounts;
	}


	FaultCounts GetReceiveCounts() const {
		return receiveCounts;
	}


	// Sends a reordered frame that no next frame has followed. The first call only marks it as waited for, the next one sends it.
	void Poll() {
		if (!sendHeldValid) {
			return;
		}

		if (!sendHeldWaited) {
			sendHeldWaited = true;
			return;
		}

		SendHeldFrame();
	}


	MacAddress GetMacAddress() const override {
		return wrapped.GetMacAddress();
	}


	uint16 GetMtu() const override {
		return wrapped.GetMtu();
	}


	bool IsLinkUp() const override {
		return wrapped.IsLinkUp();
	}


	ResultStatus SetLinkStateHandler(LinkStateDelegate handler) override {
		return wrapped.SetLinkStateHandler(handler);
	}


	ResultStatus SendFrame(std::span<const uint8> frame) override {
		if (frame.size() < MinFrameSize || frame.size() > MaxFrameSize) {
			return ResultStatus::invalidParameter;
		}

		if (Roll(sendRates.loss)) {
			sendCounts.lost++;
			return ResultStatus::ok;
		}

		Slot current = MakeSlot(frame);
		bool flipped = current.length > FrameHeaderSize && Roll(sendRates.bitFlip);
		if (flipped) {
			FlipBit(current);
		}

		if (!sendHeldValid && Roll(sendRates.reorder)) {
			sendHeld = current;
			sendHeldValid = true;
			sendHeldWaited = false;
			sendCounts.reordered++;
			if (flipped) {
				sendCounts.flipped++;
			}

			return ResultStatus::ok;
		}

		ResultStatus status = wrapped.SendFrame(ViewOf(current));
		if (status != ResultStatus::ok) {
			return status;
		}

		if (flipped) {
			sendCounts.flipped++;
		}

		if (Roll(sendRates.duplicate) && wrapped.SendFrame(ViewOf(current)) == ResultStatus::ok) {
			sendCounts.duplicated++;
		}

		SendHeldFrame();
		return ResultStatus::ok;
	}


	std::span<const uint8> PeekFrame() override {
		if (readyOutstanding) {
			return ViewOf(ready[readyHead]);
		}

		FillReady();
		if (readyCount == 0U) {
			return {};
		}

		readyOutstanding = true;
		return ViewOf(ready[readyHead]);
	}


	ResultStatus ReleaseFrame(std::span<const uint8> frame) override {
		if (readyCount == 0U) {
			return ResultStatus::notFound;
		}

		const Slot& head = ready[readyHead];
		if (!readyOutstanding || frame.data() != head.bytes.data() || frame.size() != head.length) {
			return ResultStatus::invalidParameter;
		}

		readyHead = (readyHead + 1U) % readySlots;
		readyCount--;
		readyOutstanding = false;
		return ResultStatus::ok;
	}


private:
	uint32 NextRandom() {
		state ^= state << 13U;
		state ^= state >> 17U;
		state ^= state << 5U;
		return state;
	}


	bool Roll(uint16 chance) {
		return chance > 0U && (NextRandom() % perThousand) < chance;
	}


	static Slot MakeSlot(std::span<const uint8> frame) {
		Slot slot;
		std::copy(frame.begin(), frame.end(), slot.bytes.begin());
		slot.length = frame.size();
		return slot;
	}


	static std::span<const uint8> ViewOf(const Slot& slot) {
		return std::span<const uint8>(slot.bytes.data(), slot.length);
	}


	// Flips one bit of the payload: the bytes behind the Ethernet header, chosen by the generator.
	void FlipBit(Slot& slot) {
		std::size_t payloadLength = slot.length - FrameHeaderSize;
		std::size_t offset = FrameHeaderSize + (NextRandom() % payloadLength);
		uint32 bit = NextRandom() % 8U;
		slot.bytes[offset] = static_cast<uint8>(slot.bytes[offset] ^ static_cast<uint8>(1U << bit));
	}


	void SendHeldFrame() {
		if (!sendHeldValid) {
			return;
		}

		if (wrapped.SendFrame(ViewOf(sendHeld)) == ResultStatus::ok) {
			sendHeldValid = false;
		}
	}


	void PushReady(const Slot& slot) {
		ready[(readyHead + readyCount) % readySlots] = slot;
		readyCount++;
	}


	void PushReceiveHeld() {
		PushReady(receiveHeld);
		receiveHeldValid = false;
	}


	// Moves the frames of the wrapped link into the ready queue, while the queue has room for a frame, its duplicate and the held frame.
	// A frame that is held waits for the next one. When no next one comes, the first call only marks it, and the next call moves it.
	void FillReady() {
		for (;;) {
			if (readyCount + 3U > readySlots) {
				return;
			}

			std::span<const uint8> arrived = wrapped.PeekFrame();
			if (arrived.empty()) {
				if (receiveHeldValid) {
					if (!receiveHeldWaited) {
						receiveHeldWaited = true;
						return;
					}

					PushReceiveHeld();
				}

				return;
			}

			Slot current = MakeSlot(arrived);
			static_cast<void>(wrapped.ReleaseFrame(arrived));
			if (Roll(receiveRates.loss)) {
				receiveCounts.lost++;
				continue;
			}

			if (current.length > FrameHeaderSize && Roll(receiveRates.bitFlip)) {
				FlipBit(current);
				receiveCounts.flipped++;
			}

			if (!receiveHeldValid && Roll(receiveRates.reorder)) {
				receiveHeld = current;
				receiveHeldValid = true;
				receiveHeldWaited = false;
				receiveCounts.reordered++;
				continue;
			}

			PushReady(current);
			if (Roll(receiveRates.duplicate)) {
				receiveCounts.duplicated++;
				PushReady(current);
			}

			if (receiveHeldValid) {
				PushReceiveHeld();
			}
		}
	}
};
