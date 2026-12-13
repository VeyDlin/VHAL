#include <DemoUsbBench/DemoUsbBench.h>
#include <DemoUsbBench/Descriptors/BenchDescriptors.h>
#include <DemoUsbBench/Flash/BenchFlash.h>
#include <DemoUsbBench/Function/BenchFunction.h>
#include <Drivers/Bus/FlashBus/SpiFlashBus.h>
#include <Drivers/Memory/NOR/IC/W25Q128JV.h>
#include <Drivers/Memory/NOR/SpiNor.h>
#include <Protocols/Rtt/RttChannel.h>
#include <Protocols/USB/Descriptor/USBSerialNumber.h>
#include <Protocols/USB/Device/USBDevice.h>
#include <array>


// The SWD reader sees these counters. Once per second the main loop copies the function's snapshot into them, one field at a
// time, because a volatile struct cannot be assigned as a whole.
volatile BenchProtocol::Counters benchCounters __attribute__((used)) = {};


// The result of BSP::Init(), readable over SWD. ok means the clock started.
volatile ResultStatus benchInitStatus __attribute__((used)) = ResultStatus::ok;


namespace DemoUsbBench {
namespace {


// The console: RTT channel 0, 1 KB up and 64 bytes down. System::console writes to it through the handler set in Run.
RttChannel<1024, 64> rtt;

constexpr uint32 statusIntervalMs = 1000U;
// The Reconnect request is acknowledged with its status stage. The pull-up stays on for these few milliseconds, so the
// host takes that stage before the device disappears.
constexpr uint32 reconnectSettleMs = 5U;

// The SPI clock of the flash, in MHz: 8, 16 or 32 (the CMake option VHAL_BENCH_SPIM_MHZ). The NOR test uses 8 MHz.
constexpr uint32 flashClockMhz = VHAL_BENCH_SPIM_MHZ;
static_assert(flashClockMhz == 8U || flashClockMhz == 16U || flashClockMhz == 32U, "VHAL_BENCH_SPIM_MHZ must be 8, 16 or 32");
constexpr uint32 flashClockHz = flashClockMhz * 1000000U;

// The device ID of the nRF52840 (FICR DEVICEID, two 32-bit words): 8 bytes, which the serial number text shows as 16 hex digits.
constexpr uint32 deviceIdBytes = 8U;

// The flash of the module: the same chip and the same bus as the NOR test.
SpiFlashBus<SPIAdapterNRF52> bus(BSP::flashSpi);
SpiNor<Address3> flash(bus, SpiNor<Address3>::Config{ .busyTimeoutMs = 0, .chipIndex = 0, .part = &SpiNorIC::W25Q128JV });
BenchFlash benchFlash(flash);
BenchFunction benchFunction(BenchUsb::Function(0), benchFlash);
std::array<USBFunction*, 1> functions = { &benchFunction };
USBDeviceAdapter::Parameters usbParameters;
USBDevice usbDevice(BSP::usbAdapter, BenchUsb::Set, functions);

// The serial number descriptor, kept in static storage, as the device requires.
std::array<uint8, 2 + 4 * deviceIdBytes> serialDescriptor{};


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

	ResultStatus status = MakeUSBSerialNumberDescriptor(deviceId, serialDescriptor);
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


// The Reconnect request sets a flag in the interrupt. The disconnect happens here, in the main loop, because Stop() changes
// endpoint state and the interrupt must not do that. The pull-up is off for the requested time, then the device attaches again
// and the host enumerates it anew. Returns true when a Reconnect was handled.
bool HandleReconnect() {
	uint16 delayMs = 0;
	if (!benchFunction.TakeReconnectRequest(delayMs)) {
		return false;
	}

	System::DelayMs(reconnectSettleMs);

	System::CriticalSection(true);
	usbDevice.Stop();
	System::CriticalSection(false);

	System::DelayMs(delayMs);

	ResultStatus status = usbDevice.Start(usbParameters);

	// The restarted device counts its adapter errors from zero, so the function's baseline starts again from zero.
	benchFunction.ResetUsbErrorBaseline();

	const char* result = "failed";
	if (status == ResultStatus::ok) {
		result = "ok";
	}

	System::console << "reconnect " << result << Console::endl;
	return true;
}


// Prints the device state when it changed since the last call. Connect, the bus reset, suspend and resume all show here.
bool PrintStateChange(USBDeviceState& lastState) {
	USBDeviceState state = usbDevice.GetState();
	if (state == lastState) {
		return false;
	}

	System::console << "usb state " << USBDeviceStateName(lastState) << " -> " << USBDeviceStateName(state) << Console::endl;
	lastState = state;
	return true;
}


// Prints a bench request that the device has taken since the last call (SetMode, ResetCounters, Reconnect, FillFlash, SelectSource).
bool PrintRequest() {
	uint8 request = 0;
	uint16 value = 0;
	if (!benchFunction.TakeRequestRecord(request, value)) {
		return false;
	}

	System::console << "request " << static_cast<uint32>(request) << " value " << static_cast<uint32>(value) << Console::endl;
	return true;
}


void PrintStatus() {
	benchFunction.SetUsbErrorTotal(usbDevice.GetErrorCount());

	BenchProtocol::Counters counters{};
	benchFunction.TakeCountersSnapshot(counters);

	benchCounters.bytesSent = counters.bytesSent;
	benchCounters.bytesReceived = counters.bytesReceived;
	benchCounters.receiveErrors = counters.receiveErrors;
	benchCounters.firstErrorOffset = counters.firstErrorOffset;
	benchCounters.busResets = counters.busResets;
	benchCounters.usbErrors = counters.usbErrors;

	const char* stateName = USBDeviceStateName(usbDevice.GetState());

	const char* modeName = "Unknown";
	switch (benchFunction.GetMode()) {
		case BenchProtocol::Mode::Idle: {
			modeName = "Idle";
			break;
		}

		case BenchProtocol::Mode::Source: {
			modeName = "Source";
			break;
		}

		case BenchProtocol::Mode::Sink: {
			modeName = "Sink";
			break;
		}

		case BenchProtocol::Mode::SourceAndSink: {
			modeName = "SourceAndSink";
			break;
		}

		case BenchProtocol::Mode::Loopback: {
			modeName = "Loopback";
			break;
		}
	}

	// The line goes to the console ring, which never waits for the RTT channel. The field order and text are read by people on COM11; keep them as the README describes.
	System::console
		<< "t=" << System::GetMs()
		<< "ms state=" << stateName
		<< " addr=" << static_cast<uint32>(usbDevice.GetAddress())
		<< " mode=" << modeName
		<< " sent=" << counters.bytesSent
		<< " recv=" << counters.bytesReceived
		<< " rxErr=" << counters.receiveErrors
		<< " firstErr=" << counters.firstErrorOffset
		<< " busResets=" << counters.busResets
		<< " usbErr=" << counters.usbErrors
		<< Console::endl;
}


}


void Run(ResultStatus initStatus) {
	benchInitStatus = initStatus;

	rtt.Start();
	System::SetWriteHandler([](const char* text, size_t length) {
		rtt.Write(text, length);
	});
	System::SetReadHandler([]() -> int {
		return rtt.Read();
	});

	System::console << "nRF52840 USB bench" << Console::endl;
	PrintDeviceId();

	if (SetDeviceSerialNumber() != ResultStatus::ok) {
		System::console << "USB serial number failed" << Console::endl;
	}

	// The flash clock: the fastest the adapter installs at or below the option. The NOR test gets 8 MHz from the same adapter.
	SPIAdapterNRF52::Parameters flashParameters;
	flashParameters.maxSpeedHz = flashClockHz;
	flashParameters.chipSelectPin = &BSP::flashChipSelect;
	Result<uint32> flashSet = BSP::flashSpi.SetParameters(flashParameters);
	if (!flashSet.IsOk()) {
		System::console << "spi setup failed, the flash source is not usable" << Console::endl;
	} else {
		System::console << "spi clock " << flashSet.Value() << " Hz" << Console::endl;
	}

	ResultStatus flashStatus = flash.Init();
	System::console << "flash init status " << static_cast<uint32>(flashStatus) << Console::endl;

	ResultStatus usbInitStatus = BSP::InitUsb();
	if (usbInitStatus != ResultStatus::ok) {
		System::console << "USB adapter init failed, status " << static_cast<uint32>(usbInitStatus) << Console::endl;
		return;
	}

	ResultStatus status = usbDevice.Start(usbParameters);
	if (status == ResultStatus::ok) {
		System::console << "USB bench started" << Console::endl;
	} else {
		System::console << "USB start failed" << Console::endl;
		return;
	}

	USBDeviceState lastState = usbDevice.GetState();
	uint64 nextStatusMs = System::GetMs() + statusIntervalMs;
	while (true) {
		bool didWork = false;

		usbDevice.Process();
		if (HandleReconnect()) {
			didWork = true;
		}

		if (benchFlash.Step()) {
			didWork = true;
		}

		ResultStatus readStatus = ResultStatus::ok;
		if (benchFunction.ReadFlashStage(readStatus)) {
			didWork = true;
			if (readStatus != ResultStatus::ok) {
				System::console << "flash read failed, status " << static_cast<uint32>(readStatus) << Console::endl;
			}
		}

		if (PrintRequest()) {
			didWork = true;
		}

		if (PrintStateChange(lastState)) {
			didWork = true;
		}

		if (System::GetMs() >= nextStatusMs) {
			nextStatusMs += statusIntervalMs;
			PrintStatus();
			didWork = true;
		}

		// Nothing was pending in this pass: sleep until the next interrupt. The 1 ms tick wakes the loop in any case, so the stages are
		// served at least once a millisecond.
		if (!didWork) {
			__WFI();
		}
	}
}


}
