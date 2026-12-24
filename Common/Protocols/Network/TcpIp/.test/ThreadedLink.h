#pragma once
// Two EthernetLink ends wired together, for the tests whose stacks run in two threads. It does what SimulatedLink does, and each end guards its
// queue and its state with a mutex: a frame that one end sends is put in the receive queue of the other end by the sender's thread, and the
// other end's thread takes it. The mutex is never held while the service handler or the other end runs, so no two mutexes are held at once.
//
// SimulatedLink is not safe for two threads. The clock of these tests is the real one, so this file has no clock.
#include <Protocols/Network/EthernetLink.h>
#include <Utilities/DataTypes.h>
#include <algorithm>
#include <array>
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
	ThreadedLink* peer = nullptr;
	std::array<Slot, queueDepth> queue{};
	std::size_t queueHead = 0U;
	std::size_t queueCount = 0U;
	LinkStateDelegate stateHandler{};
	ServiceDelegate serviceHandler{};


public:
	explicit ThreadedLink(MacAddress address) : mac(address) {
	}


	// Wires two ends together. Each one sends to the other. Call it before either end is used by a thread.
	static void Connect(ThreadedLink& first, ThreadedLink& second) {
		first.peer = &second;
		second.peer = &first;
	}


	// Brings the link up or down. Going down loses the queued frames. Call it before the threads of the stacks start.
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
		serviceHandler = handler;
		return ResultStatus::ok;
	}


	ResultStatus SendFrame(std::span<const uint8> frame) override {
		{
			std::lock_guard<std::mutex> lock(guard);
			if (!up) {
				return ResultStatus::notReady;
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
