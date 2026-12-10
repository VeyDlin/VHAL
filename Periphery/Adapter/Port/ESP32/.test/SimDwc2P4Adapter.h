#pragma once
#include <SimDwc2P4Controller.h>
#include <Adapter/Port/ESP32/Common/USBDeviceAdapterESP.h>
#include <Adapter/Port/ESP32/Common/USBDwc2P4Limits.h>
#include <esp_private/usb_phy.h>
#include <cstdint>


// The family that binds the device adapter to the register model. The constants are those of the P4 family (USBDwc2P4Limits.h, the
// same limits as USBDwc2FamilyP4 in USBDeviceAdapterESP.h), and the accesses forward to SimDwc2P4Controller::Current(). The PHY handle
// is kept in the family as the real family keeps it, so IsClockEnabled() reads the same state on the model.
struct SimDwc2P4Family {
	static constexpr uint8 EndpointCount = USBDwc2P4Limits::EndpointCount;
	static constexpr uint16 FifoWords = USBDwc2P4Limits::FifoWords;
	static constexpr uint16 RxFifoWords = USBDwc2P4Limits::RxFifoWords;
	static constexpr bool BufferDma = false;
	static constexpr uintptr_t RegisterBase = SimDwc2P4Controller::RegisterBase;
	static inline usb_phy_handle_t phyHandle = nullptr;


	// The clock is on while the PHY is held, as on the real family.
	static bool IsClockEnabled() {
		return phyHandle != nullptr;
	}


	// As on the real family, nothing here: the PHY is released by the adapter, and IDF resets the core when it brings the PHY up.
	static void ResetPeripheral() {
	}


	static uint32 ReadRegister(uintptr_t address) {
		return SimDwc2P4Controller::Current().ReadRegister(static_cast<uint32>(address - SimDwc2P4Controller::RegisterBase));
	}


	static void WriteRegister(uintptr_t address, uint32 value) {
		SimDwc2P4Controller::Current().WriteRegister(static_cast<uint32>(address - SimDwc2P4Controller::RegisterBase), value);
	}


	static uint32 ReadFifo(uintptr_t address) {
		return SimDwc2P4Controller::Current().ReadFifo(static_cast<uint32>(address - SimDwc2P4Controller::RegisterBase));
	}


	static void WriteFifo(uintptr_t address, uint32 value) {
		SimDwc2P4Controller::Current().WriteFifo(static_cast<uint32>(address - SimDwc2P4Controller::RegisterBase), value);
	}
};


// The device adapter on the register model, for the host tests. Its destructor is the device adapter's.
using SimDwc2P4Adapter = USBDeviceAdapterESP<SimDwc2P4Family>;


// The same adapter with a FIFO RAM too small for a second double-buffered 64-byte bulk IN block: the receive FIFO and EP0 take 272
// words, and one bulk block takes 32 more, so 304 words hold the first one only.
struct SimDwc2P4SmallFifoFamily : SimDwc2P4Family {
	static constexpr uint16 FifoWords = 304;
};


using SimDwc2P4SmallFifoAdapter = USBDeviceAdapterESP<SimDwc2P4SmallFifoFamily>;


// The same model in buffer DMA mode (USBDwc2FamilyP4BufferDma's rules). The core's DMA addresses are the handles of the model (HandleOf()),
// and the cache calls are recorded in the model instead of IDF's esp_cache_msync(), so a test reads the order of the syncs and the arms.
// The handle of a buffer is not a pointer, so the tests that check the data read the caller's own buffers, which the model writes through.
struct SimDwc2P4BufferDmaFamily : SimDwc2P4Family {
	static constexpr bool BufferDma = true;
	static constexpr uint16 CacheLineBytes = 64;


	static uint32 ToDmaAddress(const void* pointer) {
		return SimDwc2P4Controller::Current().HandleOf(pointer);
	}


	// The model's memory is all DMA-capable (see esp_memory_utils.h).
	static bool IsDmaReachable(const void* pointer, std::size_t size) {
		(void)pointer;
		(void)size;
		return true;
	}


	static void CacheWriteBack(const void* pointer, std::size_t size) {
		SimDwc2P4Controller::Current().RecordCacheEvent(SimDwc2P4CacheEventKind::WriteBack, pointer, size);
	}


	static void CacheInvalidate(void* pointer, std::size_t size) {
		SimDwc2P4Controller::Current().RecordCacheEvent(SimDwc2P4CacheEventKind::Invalidate, pointer, size);
	}
};


using SimDwc2P4BufferDmaAdapter = USBDeviceAdapterESP<SimDwc2P4BufferDmaFamily>;
