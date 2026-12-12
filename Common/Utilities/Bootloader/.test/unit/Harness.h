#pragma once

#include <TestHelpers.h>
#include <VHAL.h>
#include <Utilities/Bootloader/Loader/AESFLASHBootloader.h>
#include <Utilities/Crypto/AES/AES.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>


// Flash region used by the bootloader tests: 16 KB at a fixed base, the firmware header occupies its last 8 bytes.
constexpr uint32 kFlashBase = 0x08000000;
constexpr uint32 kFlashSize = 0x4000;
constexpr uint32 kHeaderAddress = kFlashBase + kFlashSize - 8;
constexpr uint32 kEraseStep = 0x1000;


namespace Harness {


using TestHelpers::AsBytes;
using TestHelpers::ResetSystem;


// Reference CRC-32 (IEEE 802.3, reflected), the same parameters as Crc::CRC_32().
inline uint32 Crc32(std::span<const uint8> data) {
	uint32 crc = 0xFFFFFFFF;

	for (const uint8 byte : data) {
		crc ^= byte;

		for (int bit = 0; bit < 8; bit++) {
			if ((crc & 1) != 0) {
				crc = (crc >> 1) ^ 0xEDB88320;
			} else {
				crc = crc >> 1;
			}
		}
	}

	return crc ^ 0xFFFFFFFF;
}


inline std::vector<uint8> LittleEndian32(uint32 value) {
	std::vector<uint8> bytes;
	bytes.push_back(static_cast<uint8>(value));
	bytes.push_back(static_cast<uint8>(value >> 8));
	bytes.push_back(static_cast<uint8>(value >> 16));
	bytes.push_back(static_cast<uint8>(value >> 24));
	return bytes;
}


// FirmwareHeader on the wire: crc32 first, then size, both little-endian.
inline std::vector<uint8> FirmwareHeaderBytes(uint32 crc, uint32 size) {
	std::vector<uint8> header = LittleEndian32(crc);
	std::vector<uint8> sizeBytes = LittleEndian32(size);
	header.insert(header.end(), sizeBytes.begin(), sizeBytes.end());
	return header;
}


inline uint32 ReadLe32(const std::vector<uint8>& bytes, size_t offset) {
	return static_cast<uint32>(bytes[offset])
		| (static_cast<uint32>(bytes[offset + 1]) << 8)
		| (static_cast<uint32>(bytes[offset + 2]) << 16)
		| (static_cast<uint32>(bytes[offset + 3]) << 24);
}


// Deterministic, non-uniform test pattern (never all 0xFF, so erased flash cannot hide a missing write).
inline std::vector<uint8> MakeImage(size_t size, uint8 seed) {
	std::vector<uint8> image(size);

	for (size_t i = 0; i < size; i++) {
		image[i] = static_cast<uint8>(seed + i * 7 + (i >> 8) * 13);
	}

	return image;
}


inline std::vector<uint8> FlashRead(const FakeFlash& flash, uint32 address, size_t size) {
	size_t offset = address - kFlashBase;
	return std::vector<uint8>(flash.memory.begin() + offset, flash.memory.begin() + offset + size);
}


inline void FillFlash(FakeFlash& flash, uint8 value) {
	std::fill(flash.memory.begin(), flash.memory.end(), value);
}


// Test double for the abstract bootloader: no-op start, erase in 4 KB steps, optional forced erase status.
template<typename Base>
class TestBootloader : public Base {
public:
	uint32 startCount = 0;
	uint32 eraseIterations = 0;
	std::optional<ResultStatus> eraseStatusOverride;


	template<typename... Args>
	explicit TestBootloader(Args&&... args) : Base(std::forward<Args>(args)...) { }


protected:
	bool OnCheckBootloaderRequest() const override {
		return true;
	}


	bool OnStartApplication() override {
		startCount++;
		return true;
	}


	ResultStatus OnEraseIteration(uint32 address, uint32 endAddress, uint32 iteration, uint32& bytesErased) override {
		(void)iteration;
		eraseIterations++;

		if (eraseStatusOverride.has_value()) {
			bytesErased = 0;
			return *eraseStatusOverride;
		}

		uint32 chunk = std::min(kEraseStep, endAddress - address);
		this->flashAdapter.Erase(address, chunk);
		bytesErased = chunk;

		if (address + chunk >= endAddress) {
			return ResultStatus::ok;
		}

		return ResultStatus::inProgress;
	}
};


using PlainBootloader = TestBootloader<FLASHBootloader<>>;
using AesBootloader = TestBootloader<AESFLASHBootloader<AESKeySize::AES128>>;


// Decryption hook that always fails, for the CryptoError path.
class DecryptFailBootloader : public PlainBootloader {
public:
	template<typename... Args>
	explicit DecryptFailBootloader(Args&&... args) : PlainBootloader(std::forward<Args>(args)...) { }


protected:
	std::span<uint8> OnDecryptData(std::span<uint8> data) override {
		(void)data;
		return std::span<uint8>();
	}
};


// Independent AES-CTR reference: keystream block i is AES(IV + i) with a 128-bit big-endian counter.
inline void IncrementCounter(std::array<uint8, 16>& counter) {
	for (size_t i = counter.size(); i-- > 0;) {
		counter[i] = static_cast<uint8>(counter[i] + 1);

		if (counter[i] != 0) {
			return;
		}
	}
}


inline std::vector<uint8> CtrReference(const std::array<uint8, 16>& key, const std::array<uint8, 16>& iv, std::span<const uint8> input) {
	AES128 aes(key);
	std::vector<uint8> output(input.size());
	std::array<uint8, 16> counter = iv;

	for (size_t offset = 0; offset < input.size(); offset += 16) {
		std::array<uint8, 16> keystream = counter;
		aes.EncryptECB(keystream);

		for (size_t i = 0; i < 16 && offset + i < input.size(); i++) {
			output[offset + i] = static_cast<uint8>(input[offset + i] ^ keystream[i]);
		}

		IncrementCounter(counter);
	}

	return output;
}


// Independent AES-CBC encryption reference (input must be a multiple of 16 bytes).
inline std::vector<uint8> CbcEncryptReference(const std::array<uint8, 16>& key, const std::array<uint8, 16>& iv, std::span<const uint8> plain) {
	AES128 aes(key);
	std::vector<uint8> output(plain.size());
	std::array<uint8, 16> chain = iv;

	for (size_t offset = 0; offset < plain.size(); offset += 16) {
		std::array<uint8, 16> block{};

		for (size_t i = 0; i < 16; i++) {
			block[i] = static_cast<uint8>(plain[offset + i] ^ chain[i]);
		}

		aes.EncryptECB(block);
		std::copy(block.begin(), block.end(), output.begin() + offset);
		chain = block;
	}

	return output;
}


// FIPS-197 Appendix B key.
inline std::array<uint8, 16> TestKey() {
	return { 0x2b, 0x7e, 0x15, 0x16, 0x28, 0xae, 0xd2, 0xa6, 0xab, 0xf7, 0x15, 0x88, 0x09, 0xcf, 0x4f, 0x3c };
}


inline std::array<uint8, 16> TestIv() {
	return { 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1A, 0x1B, 0x1C, 0x1D, 0x1E, 0x1F };
}


// A second IV for the same key; its low counter bytes carry into the next byte within a long image.
inline std::array<uint8, 16> SecondIv() {
	return { 0xC0, 0xDE, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFA };
}


}
