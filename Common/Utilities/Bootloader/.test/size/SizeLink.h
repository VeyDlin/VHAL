#pragma once
#include <Protocols/VUB/LinkTraits.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Bootloader/ICommunication.h>
#include <Utilities/DataTypes.h>
#include <array>
#include <cstddef>
#include <span>

// The stub links of the bootloader size programs. Bytes come in from a volatile input buffer and go out to a volatile output buffer,
// so no code is folded away. There are no threads and no stdio, and nothing is run on the bytes: the programs measure the code.
//
// There are two links. The raw link is the USB shape: ICommunication with no protocol. The stream link is the stream end of the VUB
// stack, which the VUB probes measure.


constexpr std::size_t SizeBufferSize = 64;
constexpr uint32 SizeRounds = 8;


inline volatile uint8 sizeInput[SizeBufferSize] = {};
inline volatile std::size_t sizeInputLength = 0;
inline volatile uint8 sizeOutput[SizeBufferSize] = {};
inline volatile std::size_t sizeOutputLength = 0;
inline volatile uint32 sizeReceivedBytes = 0;


// Keeps the bytes of a packet in the output buffer. The packet is refused when it does not fit.
inline bool SizeWriteOutput(std::span<const uint8> data) {
	if (data.size() > SizeBufferSize) {
		return false;
	}

	for (std::size_t index = 0; index < data.size(); index++) {
		sizeOutput[index] = data[index];
	}

	sizeOutputLength = data.size();
	return true;
}


// Counts the bytes a data callback hands over, so the callback stays in every program.
inline void SizeAccept(std::span<const uint8> data) {
	uint32 sum = 0;
	for (uint8 byte : data) {
		sum = sum + byte;
	}

	sizeReceivedBytes = sizeReceivedBytes + sum;
}


// The loop of every size program: the target is polled a fixed number of rounds.
template<typename Target>
void SizeRound(Target& target) {
	for (uint32 round = 0; round < SizeRounds; round++) {
		target.Process();
	}
}


// A transport with nothing on it, of the raw shape (USB): the bytes are carried as they are, with the MTU of 64 bytes. The baseline of
// the raw rows, and the link of the raw probe.
class SizeRawLink : public ICommunication {
public:
	virtual ~SizeRawLink() = default;


	virtual ResultStatus Initialize() override {
		return ResultStatus::ok;
	}


	virtual ResultStatus SendData(std::span<const uint8> data) override {
		if (!SizeWriteOutput(data)) {
			return ResultStatus::invalidParameter;
		}

		return ResultStatus::ok;
	}


	virtual bool IsReadyToSend() const override {
		return true;
	}


	virtual bool IsConnected() const override {
		return true;
	}


	virtual void SetDataReceivedCallback(DataReceivedCallback callback) override {
		dataCallback = callback;
	}


	virtual size_t GetMaxPacketSize() const override {
		return 64;
	}


	virtual void Process() override {
		std::size_t length = sizeInputLength;
		if (length == 0) {
			return;
		}

		std::array<uint8, SizeBufferSize> copy{};
		for (std::size_t index = 0; index < length; index++) {
			copy[index] = sizeInput[index];
		}

		sizeInputLength = 0;
		if (dataCallback) {
			dataCallback(std::span<const uint8>(copy.data(), length));
		}
	}


private:
	DataReceivedCallback dataCallback;
};


// The stream end of the VUB stack: a byte-stream link of 128-byte packets (the size of the unit test's link, which holds the 96-byte
// payload and its headers) with no state report. Write keeps the bytes in the output buffer and takes all of them, as a link with room
// does. Nothing is received through it: the programs only measure the code.
class SizeStreamLink {
public:
	static constexpr VUB::LinkTraits traits = VUB::LinkTraits().MaxPacket(128).HalfDuplex().Starts(VUB::Initiator::Either);


	Result<std::size_t> Write(std::span<const uint8> bytes) {
		std::size_t accepted = bytes.size() < SizeBufferSize ? bytes.size() : SizeBufferSize;
		for (std::size_t index = 0; index < accepted; index++) {
			sizeOutput[index] = bytes[index];
		}

		sizeOutputLength = accepted;
		return accepted;
	}
};
