#pragma once
#include <Protocols/USB/Class/Common/BufferedBulkChannel.h>
#include <Protocols/USB/Class/Vendor/VendorBulkFunctionBase.h>
#include <span>


// Buffered mode of the vendor bulk function. The application queues bytes with Write() and takes received bytes with
// Read(). Both rings are ISR-safe: a RingBuffer enters a critical section for each call. Critical sections nest, so Write()
// and Read() may also be called inside the application's own section. That section masks the interrupts for its whole
// length, so it should stay short.
//
// Write() does not start a transfer. Process() fills the free IN stage and starts a transfer when the endpoint is idle, and
// every IN completion starts the next filled stage, so the application must call Process() from its loop (or a thread) to
// send data that is not followed by a completion. Process() also fills the second IN stage while the first one is in
// flight, so the interrupt does not have to read the TX ring at a transfer's end.
// Read() frees room, and Process() arms the OUT endpoint again once a whole OUT transfer fits. While it does not fit, the endpoint NAKs
// and the host keeps its data. With the default one-packet OUT transfer, a host write of any length reaches Read() whole, with or
// without a zero-length packet after it (see BufferedBulkChannel). With more packets per OUT transfer, the host must end each write
// with a short packet or a zero-length packet, or its bytes wait in the transfer.
//
// TxBufferSize and RxBufferSize are the ring sizes in bytes (see BufferedBulkChannel). PacketsPerTransfer is the length of each
// IN transfer buffer in units of 64 bytes, and OutPacketsPerTransfer is the length of the OUT transfer buffer in the same units. At
// full speed these are packets; at high speed a transfer is the units divided by eight, in 512-byte packets (see BufferedBulkChannel).
// RingCopyBytes is the copy size of one ring call, a full-speed packet by default (see BufferedBulkChannel). StageAlignment is the
// alignment of the stage buffers, 1 by default (see BufferedBulkChannel).
template<
	uint16 TxBufferSize,
	uint16 RxBufferSize,
	uint8 PacketsPerTransfer = 8,
	uint8 OutPacketsPerTransfer = 1,
	uint16 RingCopyBytes = BulkEndpointEngine::FullSpeedPacketSize,
	uint16 StageAlignment = 1>
class VendorBulkFunction : public VendorBulkFunctionBase {
public:
	// The IN transfer size. An OUT transfer is OutPacketsPerTransfer packets (see BufferedBulkChannel).
	static constexpr size_t TransferSize = BufferedBulkChannel<TxBufferSize, RxBufferSize, PacketsPerTransfer, OutPacketsPerTransfer, RingCopyBytes, StageAlignment>::TransferSize;


private:
	BufferedBulkChannel<TxBufferSize, RxBufferSize, PacketsPerTransfer, OutPacketsPerTransfer, RingCopyBytes, StageAlignment> channel;


public:
	VendorBulkFunction(std::span<const uint8> interfaces, std::span<const uint8> endpoints)
		: VendorBulkFunctionBase(interfaces, endpoints) {
		SetBulkStages(channel.GetInStages(), channel.GetOutStage());
	}


	// From the fluent builder's layout (USBDescriptors::Function()).
	explicit VendorBulkFunction(const USBFunctionLayout& layout)
		: VendorBulkFunction(layout.interfaces, layout.endpoints) {
	}


	// True while the device is configured. The bootloader's transport reads it.
	using VendorBulkFunctionBase::IsConfigured;


	// The session counter, for a caller that must notice a reset between two of its calls.
	using VendorBulkFunctionBase::GetSessionGeneration;


	// Queues bytes for the host. Returns how many were queued: fewer than data.size() when the TX ring fills, and 0 while
	// the function is not configured.
	uint16 Write(std::span<const uint8> data) {
		if (!IsConfigured()) {
			return 0;
		}

		return channel.Write(data);
	}


	// Copies received bytes into data and returns how many were copied. Returns 0 while the function is not configured.
	uint16 Read(std::span<uint8> data) {
		if (!IsConfigured()) {
			return 0;
		}

		return channel.Read(data);
	}


	// Received bytes waiting for Read().
	uint16 GetReadableCount() const {
		if (!IsConfigured()) {
			return 0;
		}

		return channel.GetReadableCount();
	}


	// Bytes Write() can queue now.
	uint16 GetWritableCount() const {
		if (!IsConfigured()) {
			return 0;
		}

		return channel.GetWritableCount();
	}


protected:
	size_t ProduceIn(std::span<uint8> packets) override {
		return channel.ProduceIn(packets);
	}


	void CommitIn(size_t count) override {
		channel.CommitIn(count);
	}


	void RollbackIn() override {
		channel.RollbackIn();
	}


	bool HasMoreIn() const override {
		return channel.HasQueuedIn();
	}


	// The host of a ring channel reads until a short packet, so an idle run ends with a zero-length packet.
	bool EndsIdleRunsWithZeroLengthPacket() const override {
		return true;
	}


	bool CanAcceptOut() const override {
		return channel.CanAcceptOut();
	}


	void StoreOut(std::span<const uint8> data) override {
		channel.StoreOut(data);
	}


	void ResetData() override {
		channel.ResetData();
	}
};
