#pragma once
// Two EthernetLink ends wired together, for the tests whose stacks run in two threads. Each end guards its queue and its state with a mutex:
// a frame that one end sends is put in the receive queue of the other end by the sender's thread, and the other end's thread takes it. The
// mutex is never held while the service handler or the other end runs, so no two mutexes are held at once.
//
// DropNextSent(count) makes the next count frames that an end sends vanish on the wire, with SendFrame still returning ok. A link built with
// withService false refuses SetServiceHandler() with notSupported, as a link without a service handler does. The clock of these tests is the
// real one, so this file has no clock.
#include <Protocols/Network/EthernetLink.h>
#include <Utilities/DataTypes.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <mutex>
#include <span>


class ThreadedLink : public EthernetLink {
public:
	static constexpr std::size_t queueDepth = 16;


private:
	struct Slot {
		std::array<uint8, EthernetLink::MaxFrameSize> bytes{};
		std::size_t length = 0U;
	};


	mutable std::mutex guard;
	MacAddress mac{};
	bool up = true;
	bool withService = true;
	std::size_t dropsLeft = 0U;
	ThreadedLink* peer = nullptr;
	std::array<Slot, queueDepth> queue{};
	std::size_t queueHead = 0U;
	std::size_t queueCount = 0U;
	LinkStateDelegate stateHandler{};
	ServiceDelegate serviceHandler{};
	std::array<int64, 16> sentLog{};
	std::size_t sentCount = 0U;


public:
	explicit ThreadedLink(MacAddress address, bool serviceGiven = true) : mac(address), withService(serviceGiven) {
	}


	// Wires two ends together. Each one sends to the other. Call it before either end is used by a thread.
	static void Connect(ThreadedLink& first, ThreadedLink& second) {
		first.peer = &second;
		second.peer = &first;
	}


	// Brings the link up or down. Going down loses the queued frames. The state handler runs, and a link that comes up calls the service handler.
	void SetUp(bool state) {
		{
			std::lock_guard<std::mutex> lock(guard);
			up = state;
			if (!state) {
				queueCount = 0U;
			}
		}

		if (stateHandler) {
			stateHandler(state);
		}

		if (state && serviceHandler) {
			serviceHandler();
		}
	}


	// Makes the next count frames that this end sends vanish on the wire.
	void DropNextSent(std::size_t count) {
		std::lock_guard<std::mutex> lock(guard);
		dropsLeft = count;
	}


	// Puts a frame in this end's receive queue, as if it came from the wire. A frame that arrives while the link is down is lost, and ok is
	// returned, as the wire does. busy when the queue is full.
	ResultStatus Inject(std::span<const uint8> frame) {
		{
			std::lock_guard<std::mutex> lock(guard);
			if (!up) {
				return ResultStatus::ok;
			}

			if (queueCount == queueDepth) {
				return ResultStatus::busy;
			}

			Slot& slot = queue[(queueHead + queueCount) % queueDepth];
			std::copy(frame.begin(), frame.end(), slot.bytes.begin());
			slot.length = frame.size();
			queueCount++;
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
		std::lock_guard<std::mutex> lock(guard);
		return up;
	}


	ResultStatus SetLinkStateHandler(LinkStateDelegate handler) override {
		stateHandler = handler;
		return ResultStatus::ok;
	}


	ResultStatus SetServiceHandler(ServiceDelegate handler) override {
		if (!withService) {
			return ResultStatus::notSupported;
		}

		serviceHandler = handler;
		return ResultStatus::ok;
	}


	// The frames that this end has sent, and the time at which each left the link, in microseconds of the steady clock: the wire's time, for the
	// tests of the timers. The first 16 frames are kept.
	std::size_t SentCount() const {
		std::lock_guard<std::mutex> lock(guard);
		return sentCount;
	}


	int64 SentAtUs(std::size_t index) const {
		std::lock_guard<std::mutex> lock(guard);
		return index < sentLog.size() ? sentLog[index] : 0;
	}


	ResultStatus SendFrame(std::span<const uint8> frame) override {
		{
			std::lock_guard<std::mutex> lock(guard);
			if (!up) {
				return ResultStatus::notReady;
			}

			if (sentCount < sentLog.size()) {
				sentLog[sentCount] = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
			}

			sentCount++;
			if (dropsLeft > 0U) {
				dropsLeft--;
				return ResultStatus::ok;
			}
		}

		if (frame.size() < MinFrameSize || frame.size() > MaxFrameSize) {
			return ResultStatus::invalidParameter;
		}

		if (peer != nullptr) {
			return peer->Inject(frame);
		}

		return ResultStatus::ok;
	}


	// The head of the receive queue. The span stays valid until ReleaseFrame, since Inject writes only behind the head.
	std::span<const uint8> PeekFrame() override {
		std::lock_guard<std::mutex> lock(guard);
		if (queueCount == 0U) {
			return {};
		}

		const Slot& head = queue[queueHead];
		return std::span<const uint8>(head.bytes.data(), head.length);
	}


	ResultStatus ReleaseFrame(std::span<const uint8> frame) override {
		std::lock_guard<std::mutex> lock(guard);
		if (queueCount == 0U) {
			return ResultStatus::notFound;
		}

		const Slot& head = queue[queueHead];
		if (frame.data() != head.bytes.data() || frame.size() != head.length) {
			return ResultStatus::invalidParameter;
		}

		queueHead = (queueHead + 1U) % queueDepth;
		queueCount--;
		return ResultStatus::ok;
	}
};
