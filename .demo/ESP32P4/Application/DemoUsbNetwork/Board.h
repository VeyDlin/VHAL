#pragma once
#include <Bsp.h>
#include <DemoProducts.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <cstddef>
#include <span>
#include <string_view>


// The board of the network demo on the ESP32-P4, as UsbNetwork/BoardContract.h asks for it. The USB device is the BSP's OTG HS core in buffer
// DMA mode, at high speed. The random words come from esp_random(), which is the chip's hardware generator, and the unique ID is the eFuse
// MAC. The kernel is FreeRTOS under ESP-IDF, which starts it before app_main(), so StartScheduler() has nothing to start. The console is the
// chip's USB Serial/JTAG, on the other Type-C connector, and the network is on the HS connector.
class Board {
public:
	static constexpr std::string_view ChipName = "ESP32-P4";
	static constexpr std::string_view RandomSourceNote = "The random words come from esp_random(), the chip's hardware random number generator. "
		"The chip has no radio, so the noise comes from its SAR ADC, which ESP-IDF keeps enabled after the start. The generator's own "
		"secondary entropy source is on too.";
	// The 6-byte eFuse MAC, written twice: the shared code reads 12 bytes (the host's MAC and the device's MAC are 6 bytes each, and the
	// serial number is the 12 bytes in hex). See ReadUniqueId().
	static constexpr std::size_t UniqueIdSize = 12U;
	// The USB device runs at high speed: the descriptors have their high-speed forms and the port is asked for highSpeed.
	static constexpr bool HighSpeed = true;
	// The stack depths of the threads, in words. The RISC-V port needs more than the Cortex-M boards: the runner and the web thread have 1024
	// words, and each stream service 768. These values are not measured on the board yet.
	static constexpr uint32 RunnerStackWords = 1024U;
	static constexpr uint32 WebStackWords = 1024U;
	static constexpr uint32 StreamStackWords = 768U;
	// 5 TCP connections of 16384-byte rings each way: 160 KB of the chip's internal RAM. The rings stay in internal RAM in this step.
	static constexpr uint32 TcpConnections = 5U;
	static constexpr uint32 TcpRingBytes = 16384U;
	// Four full segments of 1460 bytes for each stream service, so a service writes whole segments.
	static constexpr std::size_t StreamBufferBytes = 4U * 1460U;
	static constexpr std::size_t HttpWriteBufferBytes = 4U * 1460U;
	// The NCM queues: an NTB of 16384 bytes each way, and 16 frames queued each way. The NCM buffers are internal RAM (see the function object
	// of DemoUsbNetwork.cpp), and their alignment decides whether the core moves them without a copy (see the Readme of this demo).
	static constexpr uint16 NcmInNtbBytes = 16384U;
	static constexpr uint16 NcmOutNtbBytes = 16384U;
	static constexpr std::size_t NcmTxFrames = 16U;
	static constexpr std::size_t NcmRxFrames = 16U;
	static constexpr uint16 ProductId = DemoProducts::NetworkP4ProductId;


public:
	static UsbDeviceAdapter& UsbAdapter();
	static void ReadUniqueId(std::span<uint8, UniqueIdSize> uniqueId);
	static uint32 RandomWord();
	static Result<uint32> RandomSamples();
	static uint32 NowMs();
	static void StartScheduler();
};
