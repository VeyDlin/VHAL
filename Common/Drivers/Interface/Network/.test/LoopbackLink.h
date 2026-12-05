#pragma once
#include <Drivers/Interface/Network/EthernetLink.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <span>


// A link with no hardware, for the contract tests. SendFrame() copies the frame into one slot and that slot becomes the received
// frame, so the view PeekFrame() returns points at the link's own storage. The state and the MAC are set by the test, and the state
// handler runs in the caller's context. A frame is outstanding until it is released; SendFrame() is busy meanwhile, as a link with
// one buffer is. Going down discards the outstanding frame, as the contract allows.
class LoopbackLink : public EthernetLink {
public:
	static constexpr std::size_t SlotSize = EthernetLink::MaxFrameSize;


	MacAddress mac{};
	uint16 mtu = EthernetLink::DefaultMtu;
	bool up = false;


private:
	std::array<uint8, SlotSize> slot{};
	std::size_t receivedLength = 0;
	bool received = false;
	LinkStateDelegate linkStateHandler{};


public:
	MacAddress GetMacAddress() const override {
		return mac;
	}


	uint16 GetMtu() const override {
		return mtu;
	}


	bool IsLinkUp() const override {
		return up;
	}


	ResultStatus SetLinkStateHandler(LinkStateDelegate value) override {
		linkStateHandler = value;
		return ResultStatus::ok;
	}


	ResultStatus SendFrame(std::span<const uint8> frame) override {
		if (!up) {
			return ResultStatus::notReady;
		}

		if (frame.size() < MinFrameSize || frame.size() > static_cast<std::size_t>(mtu) + FrameHeaderSize) {
			return ResultStatus::invalidParameter;
		}

		if (received) {
			return ResultStatus::busy;
		}

		std::copy(frame.begin(), frame.end(), slot.begin());
		receivedLength = frame.size();
		received = true;
		return ResultStatus::ok;
	}


	std::span<const uint8> PeekFrame() override {
		if (!received) {
			return {};
		}

		return std::span<const uint8>(slot.data(), receivedLength);
	}


	ResultStatus ReleaseFrame(std::span<const uint8> frame) override {
		if (!received) {
			return ResultStatus::notFound;
		}

		if (frame.data() != slot.data() || frame.size() != receivedLength) {
			return ResultStatus::invalidParameter;
		}

		received = false;
		receivedLength = 0;
		return ResultStatus::ok;
	}


	// The storage PeekFrame() lends, for the test that the view is not a copy.
	std::span<const uint8> Storage() const {
		return std::span<const uint8>(slot.data(), receivedLength);
	}


	// Sets the state and tells the handler when it changed, as a link does. Going down discards an outstanding frame.
	void SetUp(bool value) {
		if (up == value) {
			return;
		}

		up = value;
		if (!up) {
			received = false;
			receivedLength = 0;
		}

		if (linkStateHandler) {
			linkStateHandler(up);
		}
	}
};
