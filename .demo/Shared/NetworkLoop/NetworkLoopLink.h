#pragma once
// A link of the self-test: two ends wired together, with the semantics of the host helper ThreadedLink. Each end keeps its receive queue under an
// OS mutex. The mutex is not held while the service handler or the other end runs, so the two ends never lock each other.
//
// Lose(every, once) drops frames on the wire. It counts the frames that this end sends from the call on: the frame with the number once is
// dropped, and so is every frame whose number is a multiple of every. A dropped frame still gives ok, as a wire does. Zero turns an option off.
#include <OS/Mutex.h>
#include <Protocols/Network/EthernetLink.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <span>


namespace NetworkLoop {


class Link : public EthernetLink {
public:
	static constexpr std::size_t queueDepth = 4U;


private:
	// One frame of the receive queue.
	struct Slot {
		std::array<uint8, EthernetLink::MaxFrameSize> bytes{};
		std::size_t length = 0U;
	};


	// Holds the mutex of the link from its construction to its destruction.
	class Hold {
	public:
		explicit Hold(OS::Mutex& given) : mutex(given) {
			mutex.Lock(OS::Mutex::waitForEver);
		}


		~Hold() {
			mutex.UnLock();
		}


		Hold(const Hold&) = delete;
		Hold& operator=(const Hold&) = delete;


	private:
		OS::Mutex& mutex;
	};


	mutable OS::Mutex guard;
	MacAddress mac{};
	bool up = true;
	bool withService = true;
	Link* peer = nullptr;
	std::array<Slot, queueDepth> queue{};
	std::size_t queueHead = 0U;
	std::size_t queueCount = 0U;
	uint32 sentCount = 0U;
	uint32 droppedCount = 0U;
	uint32 loseEvery = 0U;
	uint32 loseOnce = 0U;
	LinkStateDelegate stateHandler{};
	ServiceDelegate serviceHandler{};


public:
	// A link with a service handler, unless serviceGiven is false: then SetServiceHandler() gives notSupported, as a link without one does.
	explicit Link(MacAddress address, bool serviceGiven = true) : mac(address), withService(serviceGiven) {
	}


	Link(const Link&) = delete;
	Link& operator=(const Link&) = delete;


	// Wires two ends together. Each one sends to the other. Call it before either end is used by another thread.
	static void Connect(Link& first, Link& second) {
		first.peer = &second;
		second.peer = &first;
	}


	// Puts a frame in the receive queue of this end, as the wire does, and then calls the service handler. A frame that comes while the link is
	// down is lost and gives ok. busy when the queue is full, and invalidParameter for a frame longer than a whole frame of the link.
	ResultStatus Inject(std::span<const uint8> frame) {
		if (frame.size() > EthernetLink::MaxFrameSize) {
			return ResultStatus::invalidParameter;
		}

		{
			Hold hold(guard);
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


	// Drops frames on the wire, as described at the top of this file. The counts of the frames start again at the call.
	void Lose(uint32 every, uint32 once) {
		Hold hold(guard);
		loseEvery = every;
		loseOnce = once;
		sentCount = 0U;
		droppedCount = 0U;
	}


	// The frames that this end has sent since the last Lose(), and how many of them the wire dropped.
	uint32 SentCount() const {
		Hold hold(guard);
		return sentCount;
	}


	uint32 DroppedCount() const {
		Hold hold(guard);
		return droppedCount;
	}


	MacAddress GetMacAddress() const override {
		return mac;
	}


	uint16 GetMtu() const override {
		return EthernetLink::DefaultMtu;
	}


	bool IsLinkUp() const override {
		Hold hold(guard);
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


	ResultStatus SendFrame(std::span<const uint8> frame) override {
		if (frame.size() < EthernetLink::MinFrameSize || frame.size() > EthernetLink::MaxFrameSize) {
			return ResultStatus::invalidParameter;
		}

		bool dropped = false;
		{
			Hold hold(guard);
			if (!up) {
				return ResultStatus::notReady;
			}

			sentCount++;
			dropped = (loseOnce != 0U && sentCount == loseOnce) || (loseEvery != 0U && sentCount % loseEvery == 0U);
			if (dropped) {
				droppedCount++;
			}
		}

		if (!dropped && peer != nullptr) {
			return peer->Inject(frame);
		}

		return ResultStatus::ok;
	}


	// The head of the receive queue. The span stays valid until ReleaseFrame: Inject writes behind the head only.
	std::span<const uint8> PeekFrame() override {
		Hold hold(guard);
		if (queueCount == 0U) {
			return {};
		}

		const Slot& head = queue[queueHead];
		return std::span<const uint8>(head.bytes.data(), head.length);
	}


	ResultStatus ReleaseFrame(std::span<const uint8> frame) override {
		Hold hold(guard);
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


}
