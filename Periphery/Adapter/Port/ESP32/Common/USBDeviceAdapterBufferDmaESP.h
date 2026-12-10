#pragma once
#include <Adapter/Port/ESP32/Common/USBDeviceAdapterESP.h>
#include <esp_cache.h>
#include <esp_memory_utils.h>
#include <cstddef>


// The buffer DMA family of the ESP32-P4 OTG HS core (USBDwc2FamilyP4BufferDma) and its adapter (AUSBBufferDma). It is a separate header so that
// a slave-mode build does not need the IDF component esp_mm: esp_cache.h is in components/esp_mm/include, and esp_memory_utils.h is in
// esp_hw_support, which the demo already requires. A user of the DMA family adds esp_mm to the REQUIRES list of its component.


// The family of the OTG HS core in buffer DMA mode: the core's AHB master moves the packets between the FIFOs and memory, so the CPU does no
// FIFO access. The core reads and writes the caller's span directly when the span qualifies (USBDwc2ESP.h), and the bounce store otherwise.
// Its cost on the P4 is 7360 bytes of DMA-capable RAM (USBDwc2ESPBounce). The cache sync is the IDF pattern of components/usb/hcd_dwc.c:300-320:
// C2M before the core reads a buffer, with the unaligned flag since the spans need not be line-aligned, and M2C after the core wrote one.
// esp_cache_msync() takes no blocking lock in interrupt context (components/esp_mm/esp_cache_msync.c:44-79, the mutex is only taken from a
// task that can yield), and the port calls it from IrqHandler().
struct USBDwc2FamilyP4BufferDma : USBDwc2FamilyP4 {
	static constexpr bool BufferDma = true;
	// The L1 cache line of the P4's internal RAM, which the cache sync aligns the invalidated ranges to (CONFIG_CACHE_L1_CACHE_LINE_SIZE, 64).
	static constexpr uint16 CacheLineBytes = 64;


	// The bus address of a buffer: the core's DMA address register takes the pointer value, since the P4 has one address space for the core.
	static uint32 ToDmaAddress(const void* pointer) {
		return static_cast<uint32>(reinterpret_cast<uintptr_t>(pointer));
	}


	// The core reads and writes the first and the last byte, so both must be DMA-capable RAM (IDF esp_ptr_dma_capable(), the internal RAM only:
	// flash rodata and PSRAM are not reachable by the core).
	static bool IsDmaReachable(const void* pointer, std::size_t size) {
		const uint8* first = static_cast<const uint8*>(pointer);
		return esp_ptr_dma_capable(first) && esp_ptr_dma_capable(first + size - 1);
	}


	// The memory the core reads is written back first. The flag UNALIGNED is allowed here (esp_cache.h:34-38, the C2M direction).
	static void CacheWriteBack(const void* pointer, std::size_t size) {
		esp_cache_msync(const_cast<void*>(pointer), size, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
	}


	// The memory the core wrote is invalidated, so the CPU reads it from memory. The caller passes cache-line aligned ranges, since M2C refuses
	// the UNALIGNED flag (esp_cache_msync.c:118-121).
	static void CacheInvalidate(void* pointer, std::size_t size) {
		esp_cache_msync(pointer, size, ESP_CACHE_MSYNC_FLAG_DIR_M2C);
	}
};


// The adapter of the same core in buffer DMA mode (USBDwc2FamilyP4BufferDma). The application uses it in place of AUSB.
using AUSBBufferDma = USBDeviceAdapterESP<USBDwc2FamilyP4BufferDma>;
