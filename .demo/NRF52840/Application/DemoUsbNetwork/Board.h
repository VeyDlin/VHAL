#pragma once
#include <Bsp.h>
#include <DemoProducts.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <cstddef>
#include <span>
#include <string_view>


// The board of the network demo on the nRF52840, as UsbNetwork/BoardContract.h asks for it. The USB device is the BSP's USBD port, the
// random words come from the chip's random number generator (RngAdapterNRF52, started at the first word), the unique ID is the FICR's, and
// the kernel is FreeRTOS. The console is RTT, and StartScheduler() starts the status line with it.
class Board {
public:
	static constexpr std::string_view ChipName = "nRF52840";
	static constexpr std::string_view RandomSourceNote = "The random words come from the chip's hardware random number generator, with its "
		"bias correction on.";
	// The FICR's two DEVICEID words and the low word of DEVICEADDR: 12 bytes, as the other boards give.
	static constexpr std::size_t UniqueIdSize = 12U;
	// The stack depths of the threads, in words. The web thread's is the largest: a page is built and sent from one call (401 words used).
	static constexpr uint32 RunnerStackWords = 512U;
	static constexpr uint32 WebStackWords = 640U;
	static constexpr uint32 StreamStackWords = 384U;
	// 5 TCP connections of 4096-byte rings each way: 40 KB of the 256 KB of RAM. The 4096 is twice the F411's ring, since the RAM allows it.
	static constexpr uint32 TcpConnections = 5U;
	static constexpr uint32 TcpRingBytes = 4096U;
	// 40 lines of the character service, two full segments. With 512 bytes the board sent 1.7 Mbit/s, with this 3.7.
	static constexpr std::size_t StreamBufferBytes = 2960U;
	static constexpr std::size_t HttpWriteBufferBytes = 1460U;
	// The NCM queues: an NTB of 4096 bytes each way is 64 full-speed packets, so one transfer carries about two full frames of 1514 bytes, and
	// the per-transfer cost is paid half as often as with 2048. Eight frames each way let the next NTB wait in the queue while one is in
	// flight. The queues take about 32 KB of RAM. These are the choices of the design; the rate is measured on the board.
	static constexpr uint16 NcmInNtbBytes = 4096U;
	static constexpr uint16 NcmOutNtbBytes = 4096U;
	static constexpr std::size_t NcmTxFrames = 8U;
	static constexpr std::size_t NcmRxFrames = 8U;
	static constexpr uint16 ProductId = DemoProducts::NetworkNrf52ProductId;
	// The USBD port runs at full speed only.
	static constexpr bool HighSpeed = false;


public:
	static UsbDeviceAdapter& UsbAdapter();
	static void ReadUniqueId(std::span<uint8, UniqueIdSize> uniqueId);
	static uint32 RandomWord();
	static Result<uint32> RandomSamples();
	static uint32 NowMs();
	static void StartScheduler();
};
