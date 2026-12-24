#pragma once
// Two EthernetLink ends wired together, for the interface tests. A frame that one end sends is put in the receive queue of the other, in order,
// and copied into the sent log of the sender. Each end holds its own receive queue, so a test can inject a frame into one end as if it came
// from the wire, and can drop the next frame that an end sends. The link state is set by the test with SetUp(): a link that is down refuses
// SendFrame with notReady, reports IsLinkUp() false, and loses the frames it had queued, as the contract allows. A new link is up, as a
// cable that is plugged in is.
//
// The clock is the fake of the tests: simulatedNowMs is what SimulatedNowMs() returns, and a test moves it by assigning to it.
#include <Protocols/Network/EthernetLink.h>
#include <Utilities/DataTypes.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <span>


inline uint32 simulatedNowMs = 0U;


inline uint32 SimulatedNowMs() {
	return simulatedNowMs;
}


class SimulatedLink : public EthernetLink {
public:
	static constexpr std::size_t queueDepth = 8;
	static constexpr std::size_t logDepth = 16;


private:
	struct Slot {
		std::array<uint8, EthernetLink::MaxFrameSize> bytes{};
		std::size_t length = 0U;
	};


	MacAddress mac{};
	bool up = true;
	bool dropNextSent = false;
	SimulatedLink* peer = nullptr;
	std::array<Slot, queueDepth> queue{};
	std::size_t queueHead = 0U;
	std::size_t queueCount = 0U;
	std::array<Slot, logDepth> sentLog{};
	std::size_t sentTotal = 0U;
	LinkStateDelegate stateHandler{};
	ServiceDelegate serviceHandler{};


public:
	explicit SimulatedLink(MacAddress address) : mac(address) {
	}


	// Wires two ends together. Each one sends to the other.
	static void Connect(SimulatedLink& first, SimulatedLink& second) {
		first.peer = &second;
		second.peer = &first;
	}


	// Brings the link up or down. Going down loses the queued frames. Each change runs the state handler, if one is set, and the service handler
	// when the link comes up.
	void SetUp(bool state) {
		up = state;
		if (!state) {
			queueCount = 0U;
		}

		if (stateHandler) {
			stateHandler(state);
		}

		if (state && serviceHandler) {
			serviceHandler();
		}
	}


	// Makes the next frame that this end sends vanish on the wire: SendFrame still returns ok, and the sent log still holds it.
	void DropNextSent() {
		dropNextSent = true;
	}


	// Puts a frame in this end's receive queue as if it came from the wire. busy when the queue is full.
	ResultStatus Inject(std::span<const uint8> frame) {
		if (queueCount == queueDepth) {
			return ResultStatus::busy;
		}

		Slot& slot = queue[(queueHead + queueCount) % queueDepth];
		std::copy(frame.begin(), frame.end(), slot.bytes.begin());
		slot.length = frame.size();
		queueCount++;
		if (serviceHandler) {
			serviceHandler();
		}

		return ResultStatus::ok;
	}


	// Frames sent by this end, counted from the first. The log keeps the last logDepth of them, so index must be below SentCount() and above
	// SentCount() minus logDepth.
	std::size_t SentCount() const {
		return sentTotal;
	}


	std::span<const uint8> SentFrame(std::size_t index) const {
		const Slot& slot = sentLog[index % logDepth];
		return std::span<const uint8>(slot.bytes.data(), slot.length);
	}


	std::size_t QueuedCount() const {
		return queueCount;
	}


	MacAddress GetMacAddress() const override {
		return mac;
	}


	uint16 GetMtu() const override {
		return EthernetLink::DefaultMtu;
	}


	bool IsLinkUp() const override {
		return up;
	}


	ResultStatus SetLinkStateHandler(LinkStateDelegate handler) override {
		stateHandler = handler;
		return ResultStatus::ok;
	}


	// A frame that arrives calls the handler, in the sender's SendFrame(), as a link does.
	ResultStatus SetServiceHandler(ServiceDelegate handler) override {
		serviceHandler = handler;
		return ResultStatus::ok;
	}


	ResultStatus SendFrame(std::span<const uint8> frame) override {
		if (!up) {
			return ResultStatus::notReady;
		}

		if (frame.size() < MinFrameSize || frame.size() > MaxFrameSize) {
			return ResultStatus::invalidParameter;
		}

		Slot& logged = sentLog[sentTotal % logDepth];
		std::copy(frame.begin(), frame.end(), logged.bytes.begin());
		logged.length = frame.size();
		sentTotal++;

		if (dropNextSent) {
			dropNextSent = false;
			return ResultStatus::ok;
		}

		if (peer != nullptr && peer->up) {
			return peer->Inject(frame);
		}

		return ResultStatus::ok;
	}


	std::span<const uint8> PeekFrame() override {
		if (queueCount == 0U) {
			return {};
		}

		const Slot& head = queue[queueHead];
		return std::span<const uint8>(head.bytes.data(), head.length);
	}


	ResultStatus ReleaseFrame(std::span<const uint8> frame) override {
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
