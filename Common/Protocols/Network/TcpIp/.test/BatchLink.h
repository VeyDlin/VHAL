#pragma once
// A link double that receives in blocks, as USB CDC-NCM does. The frames that the peer sends wait in an outer queue, behind a mutex. The work
// function of the runner calls Process(), which moves the waiting block into the inner queue, and PeekFrame() reads the inner queue. So the
// stack finds a frame after Process() has run, and after Poll() takes the block, HasFrame() is true again only when the next block has moved.
// The inner queue is used only by the thread of the runner of this end, under its lock; the outer queue is guarded by the mutex.
#include <Protocols/Network/EthernetLink.h>
#include <Utilities/DataTypes.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <mutex>
#include <span>


class BatchLink : public EthernetLink {
public:
	static constexpr std::size_t blockFrames = 16U;


private:
	struct Slot {
		std::array<uint8, EthernetLink::MaxFrameSize> bytes{};
		std::size_t length = 0U;
	};


	mutable std::mutex guard;
	MacAddress mac{};
	BatchLink* peer = nullptr;
	ServiceDelegate serviceHandler{};
	std::array<Slot, blockFrames> outer{};
	std::size_t outerHead = 0U;
	std::size_t outerCount = 0U;
	std::array<Slot, blockFrames> inner{};
	std::size_t innerHead = 0U;
	std::size_t innerCount = 0U;
	std::size_t releasedCount = 0U;


public:
	explicit BatchLink(MacAddress address) : mac(address) {
	}


	// Wires two ends together. Each one sends to the other. Call it before either end is used by a thread.
	static void Connect(BatchLink& first, BatchLink& second) {
		first.peer = &second;
		second.peer = &first;
	}


	// Moves the waiting frames of the outer queue, up to one block, into the inner queue. Called from the work function of the runner.
	void Process() {
		std::lock_guard<std::mutex> hold(guard);
		while (outerCount > 0U && innerCount < blockFrames) {
			const Slot& from = outer[outerHead];
			Slot& to = inner[(innerHead + innerCount) % blockFrames];
			std::copy(from.bytes.begin(), from.bytes.begin() + static_cast<std::ptrdiff_t>(from.length), to.bytes.begin());
			to.length = from.length;
			outerHead = (outerHead + 1U) % blockFrames;
			outerCount--;
			innerCount++;
		}
	}


	// Puts a frame in the outer queue, as the peer's wire does, and signals this end's runner. busy when the outer queue is full.
	ResultStatus Inject(std::span<const uint8> frame) {
		{
			std::lock_guard<std::mutex> hold(guard);
			if (outerCount == blockFrames) {
				return ResultStatus::busy;
			}

			Slot& slot = outer[(outerHead + outerCount) % blockFrames];
			std::copy(frame.begin(), frame.end(), slot.bytes.begin());
			slot.length = frame.size();
			outerCount++;
		}

		if (serviceHandler) {
			serviceHandler();
		}

		return ResultStatus::ok;
	}


	MacAddress GetMacAddress() const override {
		return mac;
	}


	uint16 GetMtu() const override {
		return EthernetLink::DefaultMtu;
	}


	bool IsLinkUp() const override {
		return true;
	}


	ResultStatus SetLinkStateHandler(LinkStateDelegate handler) override {
		static_cast<void>(handler);
		return ResultStatus::ok;
	}


	ResultStatus SetServiceHandler(ServiceDelegate handler) override {
		serviceHandler = handler;
		return ResultStatus::ok;
	}


	ResultStatus SendFrame(std::span<const uint8> frame) override {
		if (frame.size() < MinFrameSize || frame.size() > MaxFrameSize) {
			return ResultStatus::invalidParameter;
		}

		if (peer == nullptr) {
			return ResultStatus::ok;
		}

		return peer->Inject(frame);
	}


	std::span<const uint8> PeekFrame() override {
		std::lock_guard<std::mutex> hold(guard);
		if (innerCount == 0U) {
			return {};
		}

		const Slot& head = inner[innerHead];
		return std::span<const uint8>(head.bytes.data(), head.length);
	}


	ResultStatus ReleaseFrame(std::span<const uint8> frame) override {
		std::lock_guard<std::mutex> hold(guard);
		if (innerCount == 0U) {
			return ResultStatus::notFound;
		}

		const Slot& head = inner[innerHead];
		if (frame.data() != head.bytes.data() || frame.size() != head.length) {
			return ResultStatus::invalidParameter;
		}

		innerHead = (innerHead + 1U) % blockFrames;
		innerCount--;
		releasedCount++;
		return ResultStatus::ok;
	}


	// The frames that the stack has released so far.
	std::size_t Released() const {
		std::lock_guard<std::mutex> hold(guard);
		return releasedCount;
	}
};
