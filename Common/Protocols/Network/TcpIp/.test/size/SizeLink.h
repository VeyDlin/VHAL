#pragma once
// The fake link of the size programs. It hands out two received frames, an ARP request for our address and an echo request to it, and it
// counts the frames sent. Every program drives it, and the baseline drives it too, so the link's own code is in the baseline and the cost
// of a row is the interface's alone. The frames are the vectors of InterfaceVectors.h (arpRequestForA and echoRequestBToA1).
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/EthernetLink.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>


// Every size program runs SizeRun() once from main, and each program defines it.
void SizeRun();


inline constexpr std::array<uint8, 60> sizeArpRequestForA = {
	0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x02, 0x00, 0x00, 0x00, 0x00, 0x0B, 0x08, 0x06,
	0x00, 0x01, 0x08, 0x00, 0x06, 0x04, 0x00, 0x01, 0x02, 0x00, 0x00, 0x00, 0x00, 0x0B,
	0xC0, 0xA8, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xC0, 0xA8, 0x01, 0x0A,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00
};


inline constexpr std::array<uint8, 60> sizeEchoRequestToA = {
	0x02, 0x00, 0x00, 0x00, 0x00, 0x0A, 0x02, 0x00, 0x00, 0x00, 0x00, 0x0B, 0x08, 0x00,
	0x45, 0x00, 0x00, 0x24, 0x00, 0x01, 0x40, 0x00, 0x40, 0x01, 0xB7, 0x7C, 0xC0, 0xA8,
	0x01, 0x01, 0xC0, 0xA8, 0x01, 0x0A,
	0x08, 0x00, 0x54, 0x35, 0x12, 0x34, 0x00, 0x01, 0x61, 0x62, 0x63, 0x64, 0x65, 0x66,
	0x67, 0x68, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
};


// The clock of the size programs. Each read advances it, so no call is folded away.
inline volatile uint32 sizeTicks = 0U;


inline uint32 SizeNowMs() {
	sizeTicks = sizeTicks + 1U;
	return sizeTicks;
}


// The count of frames the programs send, and the sum of their lengths. Both are volatile, so the sends stay in every program.
inline volatile uint32 sizeFramesSent = 0U;
inline volatile uint32 sizeBytesSent = 0U;


// Keeps a value that a program computes, so that the calls which compute it stay in the image.
inline volatile uint32 sizeSink = 0U;


inline void SizeSink(uint32 value) {
	sizeSink = sizeSink + value;
}


class SizeLink : public EthernetLink {
private:
	std::size_t received = 0U;


public:
	MacAddress GetMacAddress() const override {
		return MacAddress{ { 0x02, 0x00, 0x00, 0x00, 0x00, 0x0A } };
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


	ResultStatus SendFrame(std::span<const uint8> frame) override {
		sizeFramesSent = sizeFramesSent + 1U;
		sizeBytesSent = sizeBytesSent + static_cast<uint32>(frame.size());
		return ResultStatus::ok;
	}


	std::span<const uint8> PeekFrame() override {
		if (received == 0U) {
			return std::span<const uint8>(sizeArpRequestForA);
		}

		if (received == 1U) {
			return std::span<const uint8>(sizeEchoRequestToA);
		}

		return {};
	}


	ResultStatus ReleaseFrame(std::span<const uint8> frame) override {
		static_cast<void>(frame);
		received = received + 1U;
		return ResultStatus::ok;
	}
};
