#pragma once
// Two EthernetLink ends wired together for the threaded runner tests. Each end is used from its own thread. The receive queue of each end is
// guarded by a mutex: SendFrame runs in the sender's thread and puts the frame in the other end's queue under that mutex. The service handler of
// the receiving end runs after the mutex is released, and it only signals the receiver's runner. A queued frame keeps its bytes until
// ReleaseFrame(): the sender never writes the slot at the head of the queue, only a free slot behind it.
//
// DropNextSent(count) makes the next count frames that an end sends vanish on the wire, with SendFrame still returning ok. A link built with
// withService false refuses SetServiceHandler() with notSupported, as a link without a service handler does.
#include <Protocols/Network/EthernetLink.h>
#include <Utilities/DataTypes.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <mutex>
#include <span>


class ThreadedLink : public EthernetLink {
public:
	static constexpr std::size_t queueDepth = 16U;


private:
	struct Slot {
		std::array<uint8, EthernetLink::MaxFrameSize> bytes{};
		std::size_t length = 0U;
	};


	MacAddress mac{};
	bool withService = true;
	std::atomic<bool> up{ true };
	ThreadedLink *peer = nullptr;
	std::mutex guard;
	std::array<Slot, queueDepth> queue{};
	std::size_t queueHead = 0U;
	std::size_t queueCount = 0U;
	std::size_t dropsLeft = 0U;
	LinkStateDelegate stateHandler{};
	ServiceDelegate serviceHandler{};


public:
	ThreadedLink(MacAddress address, bool serviceGiven) : mac(address), withService(serviceGiven) {
	}


	ThreadedLink(const ThreadedLink&) = delete;
	ThreadedLink& operator=(const ThreadedLink&) = delete;


	// Wires two ends together. Each one sends to the other. It is called before either end is used by a thread.
	static void Connect(ThreadedLink& first, ThreadedLink& second) {
		first.peer = &second;
		second.peer = &first;
	}


	// Makes the next count frames that this end sends vanish on the wire.
	void DropNextSent(std::size_t count) {
		std::lock_guard<std::mutex> hold(guard);
		dropsLeft = count;
	}


	MacAddress GetMacAddress() const override {
		return mac;
	}


	uint16 GetMtu() const override {
		return EthernetLink::DefaultMtu;
	}


	bool IsLinkUp() const override {
		return up.load();
	}


	// Brings the link up or down. It runs the state handler, and a link that comes up calls the service handler, so the runner's thread is woken.
	// The caller holds the lock of the stack that uses this end.
	void SetUp(bool state) {
		up.store(state);
		if (stateHandler) {
			stateHandler(state);
		}

		if (state && serviceHandler) {
			serviceHandler();
		}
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


	ResultStatus SendFrame(std::span<const uint8> frame) override {
		if (frame.size() < MinFrameSize || frame.size() > MaxFrameSize) {
			return ResultStatus::invalidParameter;
		}

		if (!up.load()) {
			return ResultStatus::notReady;
		}

		bool dropped = false;
		{
			std::lock_guard<std::mutex> hold(guard);
			if (dropsLeft > 0U) {
				dropsLeft--;
				dropped = true;
			}
		}

		if (dropped || peer == nullptr || !peer->up.load()) {
			return ResultStatus::ok;
		}

		return peer->Inject(frame);
	}


	std::span<const uint8> PeekFrame() override {
		std::lock_guard<std::mutex> hold(guard);
		if (queueCount == 0U) {
			return {};
		}

		const Slot& head = queue[queueHead];
		return std::span<const uint8>(head.bytes.data(), head.length);
	}


	ResultStatus ReleaseFrame(std::span<const uint8> frame) override {
		std::lock_guard<std::mutex> hold(guard);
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


private:
	// Queues a frame from the other end, then signals this end's runner. busy when the queue is full.
	ResultStatus Inject(std::span<const uint8> frame) {
		{
			std::lock_guard<std::mutex> hold(guard);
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
};
