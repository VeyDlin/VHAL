#pragma once
#include <Bsp.h>
#include <DemoProducts.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <cstddef>
#include <span>
#include <string_view>


// The board of the network demo on the STM32F411, as UsbNetwork/BoardContract.h asks for it. The USB device is the BSP's OTG FS port. The
// random words come from the ADC noise of Network/Entropy.h, since the F411 has no random number generator. The kernel is FreeRTOS, and
// its start is OS::Rtos::Start().
class Board {
public:
	static constexpr std::string_view ChipName = "STM32F411";
	static constexpr std::string_view RandomSourceNote = "The random words come from ADC noise, the unique ID and the cycle counter. "
		"They are weaker than a hardware generator.";
	static constexpr std::size_t UniqueIdSize = Bsp::UniqueIdSize;
	// The stack depths of the threads, in words. The web thread's is the largest: a page is built and sent from one call.
	static constexpr uint32 RunnerStackWords = 512U;
	static constexpr uint32 WebStackWords = 640U;
	static constexpr uint32 StreamStackWords = 384U;
	// 5 TCP connections of 2048-byte rings each way: 20 KB of the F411's 128 KB of RAM.
	static constexpr uint32 TcpConnections = 5U;
	static constexpr uint32 TcpRingBytes = 2048U;
	// 20 lines of the character service, which fit the ring and fill a segment, and one segment for the answers of the web service.
	static constexpr std::size_t StreamBufferBytes = 1480U;
	static constexpr std::size_t HttpWriteBufferBytes = 1460U;
	// The NCM queues: an NTB of 2048 bytes each way, and four frames queued each way.
	static constexpr uint16 NcmInNtbBytes = 2048U;
	static constexpr uint16 NcmOutNtbBytes = 2048U;
	static constexpr std::size_t NcmTxFrames = 4U;
	static constexpr std::size_t NcmRxFrames = 4U;
	static constexpr uint16 ProductId = DemoProducts::NetworkF411ProductId;
	// The OTG FS port runs at full speed only.
	static constexpr bool HighSpeed = false;


public:
	static UsbDeviceAdapter& UsbAdapter();
	static void ReadUniqueId(std::span<uint8, UniqueIdSize> uniqueId);
	static uint32 RandomWord();
	static Result<uint32> RandomSamples();
	static uint32 NowMs();
	static void StartScheduler();
};
