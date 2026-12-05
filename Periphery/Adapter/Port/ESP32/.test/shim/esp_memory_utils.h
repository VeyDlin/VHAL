#pragma once
// Desktop stand-in for the ESP-IDF memory query that SPIAdapterESP::CheckDmaBuffer calls. The host has no external memory,
// so every buffer is treated as DMA-capable. This is a model assumption: on the board esp_ptr_dma_capable() rejects a
// buffer in PSRAM.


inline bool esp_ptr_dma_capable(const void *) {
	return true;
}
