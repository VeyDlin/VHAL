#include <DemoRingStoreDownload/DemoRingStoreDownload.h>
#include <Bsp.h>
#include <DemoRingStoreDownload/Descriptors/RingStoreDownloadDescriptors.h>
#include <DemoRingStoreDownload/Flash/PumpedBlockView.h>
#include <DemoRingStoreDownload/Function/RingStoreDownloadFunction.h>
#include <Drivers/Bus/FlashBus/SpiFlashBus.h>
#include <Drivers/Memory/Nor/IC/W25Q128JV.h>
#include <Drivers/Memory/Nor/SpiNor.h>
#include <Protocols/Rtt/RttChannel.h>
#include <Protocols/Usb/Descriptor/UsbSerialNumber.h>
#include <Protocols/Usb/Device/UsbDevice.h>
#include <SensorRecord.h>
#include <Utilities/Database/RingStore/RingStore.h>
#include <array>


namespace DemoRingStoreDownload {
namespace {


// The console: RTT channel 0, 1 KB up and 64 bytes down. System::console writes to it through the handler set in Run.
RttChannel<1024, 64> rtt;

// The SPI clock of the flash: 32 MHz, the clock the ring store runs at on this board.
constexpr uint32 flashClockHz = 32000000U;

// The device ID of the nRF52840 (FICR DEVICEID, two 32-bit words): 8 bytes, which the serial number text shows as 16 hex digits.
constexpr uint32 deviceIdBytes = 8U;

// The records the main loop appends in one step. A step is short, so the USB is served between two steps.
constexpr uint32 recordsPerStep = 64U;


// The flash of the module: the same chip and bus as the bench.
SpiFlashBus<SpiAdapterNRF52> bus(Bsp::flashSpi);
SpiNor<Address3> flash(bus, SpiNor<Address3>::Config{ .busyTimeoutMs = 0, .chipIndex = 0, .part = &SpiNorIC::W25Q128JV });

// The store over the region: 240 erase units of 64 KB from address 0. The erase unit is the block view's block.
PumpedBlockView storeView(flash);
constexpr uint32 eraseUnitCount = RingStoreDownloadFunction::regionBytes / RingStoreDownloadFunction::eraseUnitBytes;
static_assert(RingStoreDownloadFunction::regionBytes % RingStoreDownloadFunction::eraseUnitBytes == 0U, "the region is a whole number of erase units");

using SensorStore = RingStore::Store<SensorRecord>;
SensorStore store(storeView, RingStore::Region{ RingStoreDownloadFunction::regionStart / RingStoreDownloadFunction::eraseUnitBytes, eraseUnitCount });

// The USB device: the vendor bulk function of the store, on the USB adapter of the BSP.
RingStoreDownloadFunction storeFunction(RingStoreDownloadUsb::Function(0), flash);
std::array<UsbFunction*, 1> functions = { &storeFunction };
UsbDeviceAdapter::Parameters usbParameters;
UsbDevice usbDevice(Bsp::usbAdapter, RingStoreDownloadUsb::Set, functions);

// The serial number descriptor, kept in static storage, as the device requires.
std::array<uint8, 2 + 4 * deviceIdBytes> serialDescriptor{};

// The fill in the main loop: whether it runs, the records it appends and the count it appends to.
bool fillRunning = false;
uint32 fillNext = 0;
uint32 fillTarget = 0;

// The state the console last printed, so a change is printed once.
RingStoreDownloadProtocol::State lastState = RingStoreDownloadProtocol::State::Idle;


// Reads the device ID. The bytes are the high word first, each word most significant byte first, so the hex text of the serial number is the
// 64-bit value as one number: DEVICEID[1] then DEVICEID[0].
void ReadDeviceId(std::array<uint8, deviceIdBytes>& deviceId) {
	uint32 high = NRF_FICR->DEVICEID[1];
	uint32 low = NRF_FICR->DEVICEID[0];
	for (uint32 index = 0; index < 4U; index++) {
		deviceId[index] = static_cast<uint8>(high >> (24U - 8U * index));
		deviceId[4U + index] = static_cast<uint8>(low >> (24U - 8U * index));
	}
}


// Gives the device its serial number string. Called once, before the first Start(); the device keeps the span.
ResultStatus SetDeviceSerialNumber() {
	std::array<uint8, deviceIdBytes> deviceId{};
	ReadDeviceId(deviceId);
	ResultStatus status = MakeUsbSerialNumberDescriptor(deviceId, serialDescriptor);
	if (status != ResultStatus::ok) {
		return status;
	}

	return usbDevice.SetSerialNumber(serialDescriptor);
}


// The device ID as 16 hex digits on the console, for the lead to match a board with its serial number.
void PrintDeviceId() {
	std::array<uint8, deviceIdBytes> deviceId{};
	ReadDeviceId(deviceId);

	const char digits[] = "0123456789ABCDEF";
	char text[2 * deviceIdBytes + 1]{};
	for (uint32 index = 0; index < deviceIdBytes; index++) {
		text[2U * index] = digits[(deviceId[index] >> 4U) & 0xFU];
		text[2U * index + 1U] = digits[deviceId[index] & 0xFU];
	}

	System::console << "device id " << static_cast<const char*>(text) << Console::endl;
}


// The pump of the format's waits: the USB device serves its requests while the flash erases. It returns false when an Abort asked the
// fill to stop, and the wait then ends.
bool PumpUsb() {
	storeFunction.SetEraseProgress(storeView.GetErasedUnits());
	usbDevice.Process();
	return !storeFunction.IsFillAbortRequested();
}


// The name of a device state, for the console.
const char* StateName(RingStoreDownloadProtocol::State state) {
	switch (state) {
		case RingStoreDownloadProtocol::State::Idle: {
			return "idle";
		}

		case RingStoreDownloadProtocol::State::Filling: {
			return "filling";
		}

		case RingStoreDownloadProtocol::State::Streaming: {
			return "streaming";
		}

		case RingStoreDownloadProtocol::State::Error: {
			return "error";
		}

		case RingStoreDownloadProtocol::State::Formatting: {
			return "formatting";
		}

		case RingStoreDownloadProtocol::State::Preparing: {
			return "preparing";
		}
	}

	return "unknown";
}


// Publishes the store's positions and sector counts for GetInfo. The store is only read here, in the main loop.
void PublishStoreLayout() {
	RingStoreLayout layout;
	layout.oldestPosition = store.GetOldestPosition();
	layout.endPosition = store.GetEndPosition();
	layout.slotsPerSector = store.GetSlotsPerSector();
	layout.sectorCount = store.SectorCount();
	storeFunction.SetStoreLayout(layout);
}


// Resolves a StartSectors request: the store finds the sector of the start position, and the stream of the sectors from it to the newest one
// starts. A position below the oldest one starts at the oldest sector and is clamped; a position at or past the end has no sector, and the
// stream is the header alone. Returns true when a request was resolved.
bool StepSectorRequest() {
	uint64 fromPosition = 0;
	uint32 number = 0;
	if (!storeFunction.TakeSectorRequest(fromPosition, number)) {
		return false;
	}

	const uint64 oldestPosition = store.GetOldestPosition();
	const uint64 endPosition = store.GetEndPosition();
	if (fromPosition >= endPosition) {
		storeFunction.CompleteSectorStream(number, 0U, 0U, 0U, false);
		return true;
	}

	const bool clamped = fromPosition < oldestPosition;
	RingStore::SectorPlace place;
	ResultStatus status = store.GetSectorOfPosition(clamped ? oldestPosition : fromPosition, place);
	if (status == ResultStatus::outOfRange) {
		// Every position from here on is a skipped one: the store holds nothing at or after it.
		storeFunction.CompleteSectorStream(number, 0U, 0U, 0U, false);
		return true;
	}

	if (status != ResultStatus::ok) {
		storeFunction.FailSectorRequest(number, status);
		System::console << "sector lookup failed, status " << static_cast<uint32>(status) << Console::endl;
		return true;
	}

	storeFunction.CompleteSectorStream(number, place.index, place.sequence, place.sectorsThroughHead, clamped);
	return true;
}


// Prints the device state when it changed since the last call, with the progress of the fill or the stream at the change. One line each.
bool PrintStateChange() {
	RingStoreDownloadStatus status;
	storeFunction.TakeStatus(status);
	if (status.state == lastState) {
		return false;
	}

	System::console << "state " << StateName(lastState) << " -> " << StateName(status.state) << " records " << status.fillWritten << " of "
		<< status.fillRequested << " stream bytes " << status.streamBytesSent << " status " << status.errorStatus << Console::endl;
	lastState = status.state;
	return true;
}


// Runs the fill: the format once, then up to recordsPerStep records per call, then the flush. Returns true when it did something. The
// records are MakeRecord(0..count-1), appended here in the main loop and never in the USB interrupt.
bool StepFill() {
	uint32 requested = 0;
	if (storeFunction.TakeFillStart(requested)) {
		fillRunning = true;
		fillNext = 0;
		fillTarget = requested;
		storeView.ResetErasedUnits();
		storeFunction.BeginFormat();
		ResultStatus formatStatus = store.Format();
		storeFunction.EndFormat();
		if (storeFunction.IsFillAbortRequested()) {
			storeFunction.FinishFill(ResultStatus::ok);
			fillRunning = false;
			System::console << "fill aborted during the format" << Console::endl;
			return true;
		}

		if (formatStatus != ResultStatus::ok) {
			storeFunction.FinishFill(formatStatus);
			fillRunning = false;
			System::console << "format failed, status " << static_cast<uint32>(formatStatus) << Console::endl;
			return true;
		}

		System::console << "fill started, records " << fillTarget << Console::endl;
		return true;
	}

	if (!fillRunning) {
		return false;
	}

	if (storeFunction.IsFillAbortRequested()) {
		storeFunction.FinishFill(ResultStatus::ok);
		fillRunning = false;
		System::console << "fill aborted at record " << fillNext << Console::endl;
		return true;
	}

	ResultStatus status = ResultStatus::ok;
	uint32 batch = 0;
	while (fillNext < fillTarget && batch < recordsPerStep && status == ResultStatus::ok) {
		status = store.Append(MakeRecord(fillNext));
		if (status == ResultStatus::ok) {
			fillNext++;
			batch++;
		}
	}

	storeFunction.SetFillWritten(fillNext);
	if (status != ResultStatus::ok) {
		storeFunction.FinishFill(status);
		fillRunning = false;
		System::console << "append failed at record " << fillNext << ", status " << static_cast<uint32>(status) << Console::endl;
		return true;
	}

	if (fillNext == fillTarget) {
		ResultStatus flushStatus = store.Flush();
		storeFunction.FinishFill(flushStatus);
		fillRunning = false;
		System::console << "fill done, records " << fillNext << ", flush status " << static_cast<uint32>(flushStatus) << Console::endl;
	}

	return true;
}


}


void Run() {
	rtt.Start();
	System::SetWriteHandler([](const char* text, size_t length) {
		rtt.Write(text, length);
	});
	System::SetReadHandler([]() -> int {
		return rtt.Read();
	});

	System::console << "nRF52840 ring store download" << Console::endl;
	PrintDeviceId();

	if (SetDeviceSerialNumber() != ResultStatus::ok) {
		System::console << "USB serial number failed" << Console::endl;
	}

	// The flash clock: the fastest the adapter installs at or below the option.
	SpiAdapterNRF52::Parameters flashParameters;
	flashParameters.maxSpeedHz = flashClockHz;
	flashParameters.chipSelectPin = &Bsp::flashChipSelect;
	Result<uint32> flashSet = Bsp::flashSpi.SetParameters(flashParameters);
	if (!flashSet.IsOk()) {
		System::console << "spi setup failed, the store is not usable" << Console::endl;
		return;
	}

	System::console << "spi clock " << flashSet.Value() << " Hz" << Console::endl;

	ResultStatus flashStatus = flash.Init();
	System::console << "flash init status " << static_cast<uint32>(flashStatus) << Console::endl;
	if (flashStatus != ResultStatus::ok) {
		return;
	}

	// The store is read as it is on the flash, so a download after a power cycle finds the records of the last fill. Mount erases nothing.
	ResultStatus mountStatus = store.Mount();
	System::console << "store mount status " << static_cast<uint32>(mountStatus) << Console::endl;
	PublishStoreLayout();

	PumpedBlockView::SetPump(PumpUsb);

	ResultStatus usbInitStatus = Bsp::InitUsb();
	if (usbInitStatus != ResultStatus::ok) {
		System::console << "USB adapter init failed, status " << static_cast<uint32>(usbInitStatus) << Console::endl;
		return;
	}

	ResultStatus status = usbDevice.Start(usbParameters);
	if (status != ResultStatus::ok) {
		System::console << "USB start failed" << Console::endl;
		return;
	}

	System::console << "ring store download started" << Console::endl;
	while (true) {
		bool didWork = false;

		usbDevice.Process();
		if (StepFill()) {
			didWork = true;
			PublishStoreLayout();
		}

		if (StepSectorRequest()) {
			didWork = true;
		}

		ResultStatus readStatus = ResultStatus::ok;
		if (storeFunction.ReadStage(readStatus)) {
			didWork = true;
			if (readStatus != ResultStatus::ok) {
				System::console << "flash read failed, status " << static_cast<uint32>(readStatus) << Console::endl;
			}
		}

		if (PrintStateChange()) {
			didWork = true;
		}

		// Nothing was pending in this pass: sleep until the next interrupt. The 1 ms tick wakes the loop in any case.
		if (!didWork) {
			__WFI();
		}
	}
}


}
