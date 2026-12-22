#include <DemoPartitionStore/DemoPartitionStore.h>
#include <Adapter/Port/ESP32/Common/PartitionFlashESP.h>
#include <Utilities/Database/KeyValueStore/KeyValueStore.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstring>
#include <span>
#include "sdkconfig.h"


namespace DemoPartitionStore {
namespace {


// The counter is one record of four bytes under key 1. The partition is the data partition labelled storage in partitions.csv.
constexpr uint16 counterKey = 1U;
constexpr uint32 counterBytes = 4U;
constexpr uint32 haltDelayMs = 1000U;
constexpr char storageLabel[] = "storage";


PartitionFlashESP storage;
KeyValueStore<counterBytes> store;


Console& Out() {
	return System::console;
}


void Halt() {
	while (true) {
		System::DelayMs(haltDelayMs);
	}
}


// Reads the counter. A key that has no value yet is a counter of 0.
ResultStatus ReadCounter(uint32& counter) {
	std::array<uint8, counterBytes> bytes {};
	uint32 length = 0;

	ResultStatus status = store.Read(counterKey, std::span<uint8>(bytes), length);
	if (status == ResultStatus::notFound) {
		counter = 0;
		return ResultStatus::ok;
	}

	if (status != ResultStatus::ok) {
		return status;
	}

	if (length != counterBytes) {
		return ResultStatus::invalidData;
	}

	std::memcpy(&counter, bytes.data(), counterBytes);
	return ResultStatus::ok;
}


}


void Run() {
	// The console goes to UART0, as in the other demos.
	Bsp::consoleSerial.SetParameters({
		.baudRate = 115200
	});
	System::SetWriteHandler([](const char* text, size_t length) {
		Bsp::consoleSerial.WriteArray(reinterpret_cast<const uint8*>(text), static_cast<uint32>(length));
	});
	Out() << "Partition store demo" << Console::endl;

	ResultStatus status = storage.Init(storageLabel);
	if (status != ResultStatus::ok) {
		Out() << "Partition storage: status " << static_cast<uint32>(status) << Console::endl;
		Halt();
	}

	status = store.Init(storage);
	if (status != ResultStatus::ok) {
		Out() << "Key-value store: status " << static_cast<uint32>(status) << Console::endl;
		Halt();
	}

	uint32 counter = 0;
	status = ReadCounter(counter);
	if (status != ResultStatus::ok) {
		Out() << "Counter read: status " << static_cast<uint32>(status) << Console::endl;
		Halt();
	}

	counter++;
	std::array<uint8, counterBytes> bytes {};
	std::memcpy(bytes.data(), &counter, counterBytes);
	status = store.Write(counterKey, std::span<const uint8>(bytes));
	if (status != ResultStatus::ok) {
		Out() << "Counter write: status " << static_cast<uint32>(status) << Console::endl;
		Halt();
	}

	uint32 readBack = 0;
	status = ReadCounter(readBack);
	if (status != ResultStatus::ok || readBack != counter) {
		Out() << "Counter read back: status " << static_cast<uint32>(status) << Console::endl;
		Halt();
	}

	Out() << "Counter: " << readBack << Console::endl;
	Halt();
}


}
