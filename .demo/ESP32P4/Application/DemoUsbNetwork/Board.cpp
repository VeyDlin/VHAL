#include <Board.h>
#include <esp_err.h>
#include <esp_mac.h>
#include <esp_random.h>
#include <esp_system.h>
#include <System/System.h>
#include <array>
#include <cstdio>


// The assert of the shared demo (DemoUsbNetwork.cpp): the file and the line go to the console, and esp_system_abort() prints the panic
// text and then restarts the chip, as CONFIG_ESP_SYSTEM_PANIC_PRINT_REBOOT says. The step's name is the file, and the line is 0 there.
extern "C" [[noreturn]] void VhalKernelAssert(const char* file, int line) {
	std::printf("VHAL assert: %s, line %d\n", file, line);
	esp_system_abort("VHAL network demo: a start step failed");
}


// The unique ID is the eFuse MAC (MAC_FACTORY, 6 bytes, read by esp_efuse_mac_get_default() in esp_mac.h). The shared code takes 12 bytes:
// bytes 0 to 5 give the host's MAC, bytes 6 to 11 the device's MAC, and the serial number is the 12 bytes in hex. Both halves carry the one
// eFuse MAC, so the two MACs differ only in the last byte of the device's (DemoProducts.h adds 1 when they are equal). The serial number
// repeats the six bytes. OPTIONAL_UNIQUE_ID (esp_efuse_table.csv, line 264) is not read.
UsbDeviceAdapter& Board::UsbAdapter() {
	return Bsp::usbAdapter;
}


void Board::ReadUniqueId(std::span<uint8, UniqueIdSize> uniqueId) {
	std::array<uint8, 6> factoryMac{};
	ESP_ERROR_CHECK(esp_efuse_mac_get_default(factoryMac.data()));
	for (std::size_t byte = 0U; byte < factoryMac.size(); byte++) {
		uniqueId[byte] = factoryMac[byte];
		uniqueId[factoryMac.size() + byte] = factoryMac[byte];
	}
}


// esp_random() returns the hardware generator's 32-bit word. The chip has no radio, so the entropy comes from the SAR ADC noise source, which
// random.rst says is kept enabled from the start on chips without a radio, and from the generator's secondary source.
uint32 Board::RandomWord() {
	return esp_random();
}


// random.rst names no call that counts the samples of the seed on this chip, so there is no count to report.
Result<uint32> Board::RandomSamples() {
	return ResultStatus::notSupported;
}


// The FreeRTOS tick of ESP-IDF is not the one used here: Bsp::Init() starts a periodic esp_timer of 1 ms that drives System::TickHandler(),
// so the tick is a millisecond count.
uint32 Board::NowMs() {
	return System::GetTick32();
}


// ESP-IDF has started FreeRTOS before app_main(), and the network demo runs in app_main() with its threads created. There is no kernel to
// start here, so nothing is done.
void Board::StartScheduler() {
}
