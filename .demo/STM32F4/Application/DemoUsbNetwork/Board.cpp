#include <Board.h>
#include <DemoUsbNetwork/Network/Entropy.h>
#include <OS/Rtos.h>
#include <System/System.h>


UsbDeviceAdapter& Board::UsbAdapter() {
	return Bsp::usbAdapter;
}


void Board::ReadUniqueId(std::span<uint8, UniqueIdSize> uniqueId) {
	Bsp::ReadUniqueId(uniqueId);
}


uint32 Board::RandomWord() {
	return DemoUsbNetwork::Entropy::NextWord();
}


Result<uint32> Board::RandomSamples() {
	return DemoUsbNetwork::Entropy::GoodSamples();
}


uint32 Board::NowMs() {
	return static_cast<uint32>(System::GetMs());
}


void Board::StartScheduler() {
	OS::Rtos::Start();
}
