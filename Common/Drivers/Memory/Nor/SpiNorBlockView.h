#pragma once
#include <Drivers/Memory/RawFlash/IRawFlash.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <span>


// A view of a SPI NOR whose erase unit is a 32 KB or a 64 KB block. The part keeps its 4 KB sector and its block erases; the view
// reports blockBytes as the eraseSize, so a user of IRawFlash (the ring store, for one) lays its erase units on the blocks. Erase
// starts the block erase of the part (EraseBlock32 or EraseBlock64) and needs the address to start a block. Every other call forwards
// to the part unchanged, so its results, and its refusals, are the part's.
//
//   SpiNor<Address3> flash(bus, config);
//   SpiNorBlockView<SpiNor<Address3>, 65536> view(flash);
//   RingStore::Store<Sample, SampleTime> store(view, RingStore::Region{ 0, 16 });
template <class Nor, uint32 blockBytes>
class SpiNorBlockView : public IRawFlash {
	static_assert(blockBytes == 32768U || blockBytes == 65536U, "SpiNorBlockView: blockBytes must be 32768 or 65536");

private:
	Nor& norPart;


public:
	// Keeps the shared Read(uint32, span) visible next to the raw Read(RawFlashAddress, span) declared below.
	using IRawFlash::Read;


	explicit SpiNorBlockView(Nor& flash) : norPart(flash) {
	}


	// The part's geometry, with the erase unit of the view.
	RawFlashGeometry GetGeometry() const override {
		RawFlashGeometry geometry = norPart.GetGeometry();
		geometry.eraseSize = blockBytes;
		return geometry;
	}


	ResultStatus Identify(RawFlashIdentity& identity) override {
		return norPart.Identify(identity);
	}


	ResultStatus Read(RawFlashAddress address, std::span<uint8> data) override {
		return norPart.Read(address, data);
	}


	ResultStatus Program(RawFlashAddress address, std::span<const uint8> data) override {
		return norPart.Program(address, data);
	}


	// Starts the erase of the block at address. The address must start a block (invalidParameter otherwise, and no command is sent).
	// The part's answer passes through: noInit before Init, accessError in a protected region, and notSupported where the part has
	// no such erase.
	ResultStatus Erase(RawFlashAddress address) override {
		if (address.unit % blockBytes != 0) {
			return ResultStatus::invalidParameter;
		}

		if constexpr (blockBytes == 32768U) {
			return norPart.EraseBlock32(address);
		}
		else {
			return norPart.EraseBlock64(address);
		}
	}


	ResultStatus EraseAll() override {
		return norPart.EraseAll();
	}


	bool IsBusy() override {
		return norPart.IsBusy();
	}


	ResultStatus WaitReady(uint32 timeoutMs) override {
		return norPart.WaitReady(timeoutMs);
	}
};
