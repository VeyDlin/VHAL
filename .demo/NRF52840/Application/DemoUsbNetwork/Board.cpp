#include <Board.h>
#include <Adapter/Port/Nordic/NRF52/RngAdapterNRF52.h>
#include <DemoUsbNetwork/Status/StatusThread.h>
#include <OS/Rtos.h>
#include <Protocols/Rtt/RttChannel.h>
#include <System/System.h>
#include <array>


namespace {
	// The console: RTT channel 0, 1 KB up and 64 bytes down, as the other nRF demos have it. The status line writes to it.
	RttChannel<1024, 64> rtt;

	// The random source: the chip's generator. It is started at the first word, and a word that does not come stops the board.
	ARng rng(NRF_RNG);
	bool rngStarted = false;

	DemoUsbNetwork::StatusThread statusThread;
}


UsbDeviceAdapter& Board::UsbAdapter() {
	return Bsp::usbAdapter;
}


// The FICR words that identify the chip, in the order of the memory: DEVICEID[0], DEVICEID[1] and DEVICEADDR[0], least significant byte first.
// The MDK gives their layout (nrf52840.h, NRF_FICR_Type); the chip's product specification is not in this repository.
void Board::ReadUniqueId(std::span<uint8, UniqueIdSize> uniqueId) {
	const std::array<uint32, 3> words = { NRF_FICR->DEVICEID[0], NRF_FICR->DEVICEID[1], NRF_FICR->DEVICEADDR[0] };
	for (std::size_t word = 0U; word < words.size(); word++) {
		for (std::size_t byte = 0U; byte < 4U; byte++) {
			uniqueId[word * 4U + byte] = static_cast<uint8>(words[word] >> (8U * byte));
		}
	}
}


uint32 Board::RandomWord() {
	if (!rngStarted) {
		if (rng.SetParameters(ARng::Parameters()) != ResultStatus::ok) {
			System::Abort("RNG did not start", __FILE__, __LINE__);
		}

		rngStarted = true;
	}

	Result<uint32> word = rng.Read();
	if (word.IsErr()) {
		System::Abort("RNG gave no word", __FILE__, __LINE__);
	}

	return word.Value();
}


Result<uint32> Board::RandomSamples() {
	return ResultStatus::notSupported;
}


uint32 Board::NowMs() {
	return static_cast<uint32>(System::GetMs());
}


void Board::StartScheduler() {
	rtt.Start();
	System::SetWriteHandler([](const char* text, size_t length) {
		rtt.Write(text, length);
	});

	OS::Rtos::CreateThread(statusThread, OS::ThreadPriority::belowNormal, "status");
	OS::Rtos::Start();
}
