#pragma once
#include <Protocols/VUB/LinkState.h>
#include <Protocols/VUB/LinkTraits.h>
#include <Protocols/VUB/PC/TransferRelease.h>
#include <Protocols/VUB/Receiver.h>
#include <Utilities/Data/ByteConverter.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <Utilities/Time/Ticks.h>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <cfgmgr32.h>
#include <setupapi.h>
#include <winusb.h>
#elif defined(__linux__)
#include <libusb-1.0/libusb.h>
#include <sys/time.h>
#else
#error "VUB::PC::BulkLink is written for Windows and Linux only"
#endif

namespace VUB::PC {


// The vendor bulk byte stream of a device (VendorBulkFunction). On Windows the device is found by its device interface GUID through
// SetupAPI, with an optional serial number of the USB device that holds the interface, and opened through WinUSB. On Linux the device is
// found by its vendor and product IDs, with an optional serial number, and the interface is claimed through libusb.
//
// Reads and writes are asynchronous with the link's own buffers, and several transfers are in flight at once. Reads: readCount reads of
// readBytes each are always pending. The oldest is fed first, and each is submitted again once its bytes are fed. A read ends at a short
// packet or a zero-length packet, so a read may be shorter than readBytes. Writes: up to writeCount writes of writeBytes each are in flight,
// and a filling buffer takes the bytes that Write gives, so several frames can share one transfer. A filling buffer is submitted when a
// transfer slot is free. Poll never waits; on Linux it handles the transfers with a zero timeout. WaitForActivity waits for a transfer to
// complete, or for a time, and is how the callers that poll the link wait between rounds. A read or write that fails reports the link down
// and closes the device without waiting: the transfers in flight are cancelled, and Poll releases the device once they have completed. Open
// again to come back. The link is reliable.
//
// Every write ends with a short packet, so the device's OUT transfer of several packets completes at the end of each write. A write
// that is a whole number of packets gets a zero-length packet after it: on Windows the SHORT_PACKET_TERMINATE policy of the OUT pipe
// is set after WinUsb_Initialize (a failure fails the open), and on Linux LIBUSB_TRANSFER_ADD_ZERO_PACKET is set on each OUT transfer
// (libusb supports it on Linux only). A write that is not a whole number of packets ends with its short packet either way.
//
// Close waits up to 200 ms for the transfers in flight; one still in flight after that is released by Poll. The destructor waits until
// every transfer has completed. Open returns busy while an earlier release is still waiting for its transfers.
class BulkLink {
public:
	// The device to open. Windows uses interfaceGuid, serial, inEndpoint and outEndpoint. Linux uses vendorId, productId,
	// interfaceNumber, serial, inEndpoint and outEndpoint. serial is optional: an empty one matches any device.
	struct Settings {
		std::string interfaceGuid;
		std::string serial;
		std::uint16_t vendorId = 0;
		std::uint16_t productId = 0;
		std::uint8_t interfaceNumber = 0;
		std::uint8_t inEndpoint = 0x86;
		std::uint8_t outEndpoint = 0x07;
	};


	// The largest packet is the payload of the bulk chain with transfers (BulkPayloadBytes in .tool/common/ActuatorCommands.h): a PART of
	// 2048 bytes with its 8-byte header. The chains check their payload against this bound.
	static constexpr LinkTraits traits = LinkTraits().Reliable().FullDuplex().ReportsState().MaxPacket(2056);


private:
	// The handle layer of a release of this link (see TransferRelease).
	class ReleaseLayer {
	public:
		explicit ReleaseLayer(BulkLink& linkObject) : link(linkObject) {
		}


		void CancelAll() {
			link.CancelTransfers();
		}


		bool InFlight() const {
			return link.TransfersInFlight();
		}


		void Progress(uint32 milliseconds) {
			link.WaitTransfers(milliseconds);
		}


		void Free() {
			link.FreeHandles();
		}


	private:
		BulkLink& link;
	};


#if !defined(_WIN32)
	// One libusb transfer of the link, and what its callback leaves for Poll or Write to take.
	struct AsyncTransfer {
		libusb_transfer* transfer = nullptr;
		bool inFlight = false;
		bool arrived = false;
		int status = 0;
		int length = 0;
	};
#endif


	// The transfers of the link. readCount reads of readBytes are always in flight. At most writeCount writes of writeBytes are in flight;
	// the write ring holds one buffer more, the filling buffer that the next Write copies into.
	static constexpr std::size_t readCount = 4;
	static constexpr std::size_t readBytes = 16384;
	static constexpr std::size_t writeCount = 2;
	static constexpr std::size_t writeBytes = 16384;
	static constexpr std::size_t writeRing = writeCount + 1;
	StateSink sink;
	bool portOpen = false;
	std::uint8_t inPipe = 0x86;
	std::uint8_t outPipe = 0x07;
	std::vector<std::uint8_t> readBuffers = std::vector<std::uint8_t>(readCount * readBytes);
	std::vector<std::uint8_t> writeBuffers = std::vector<std::uint8_t>(writeRing * writeBytes);
	// The reads are in ring order: readHead is the oldest, and its bytes are fed first. readHeadReady says the head has completed and its
	// bytes are being fed, with readAvailable of them left from readOffset.
	std::size_t readHead = 0;
	bool readHeadReady = false;
	std::size_t readOffset = 0;
	std::size_t readAvailable = 0;
	// The writes are in ring order: writeHead is the oldest write in flight, writeInFlight writes are in flight, and the filling buffer is the
	// slot after them, which holds writeFilled bytes.
	std::size_t writeHead = 0;
	std::size_t writeInFlight = 0;
	std::size_t writeFilled = 0;
	TransferRelease<ReleaseLayer> release;
#if defined(_WIN32)
	HANDLE device = INVALID_HANDLE_VALUE;
	WINUSB_INTERFACE_HANDLE usb = nullptr;
	std::array<HANDLE, readCount> readEvents{};
	std::array<HANDLE, writeRing> writeEvents{};
	std::array<OVERLAPPED, readCount> readOverlapped{};
	std::array<OVERLAPPED, writeRing> writeOverlapped{};
#else
	libusb_context* context = nullptr;
	libusb_device_handle* handle = nullptr;
	std::uint8_t interfaceNumber = 0;
	std::array<AsyncTransfer, readCount> readAsync{};
	std::array<AsyncTransfer, writeRing> writeAsync{};
#endif


public:
	BulkLink() = default;


	BulkLink(const BulkLink&) = delete;
	BulkLink& operator=(const BulkLink&) = delete;


	~BulkLink() {
		Shut(ReleaseWait::Unbounded);
	}


	// Whether a device serial matches the wanted one. An empty wanted serial matches any device.
	static bool SerialMatches(std::string_view wanted, std::string_view found) {
		return wanted.empty() || wanted == found;
	}


#if defined(_WIN32)
	// Reads a GUID in the form {8-4-4-4-12} (the braces and the hyphens are optional). False when the text is not a GUID.
	static bool ParseGuid(const std::string& text, GUID& guid) {
		std::array<std::uint8_t, 16> bytes{};
		std::size_t count = 0;
		int high = -1;
		for (char symbol : text) {
			if (symbol == '{' || symbol == '}' || symbol == '-') {
				continue;
			}

			int value = HexValue(symbol);
			if (value < 0 || count >= 32) {
				return false;
			}

			if (high < 0) {
				high = value;
			} else {
				bytes[count / 2] = static_cast<std::uint8_t>(high * 16 + value);
				high = -1;
			}

			count++;
		}

		if (count != 32 || high >= 0) {
			return false;
		}

		guid.Data1 = static_cast<DWORD>(ByteConverter::Get<std::uint32_t, ByteOrder::big>(bytes, 0));
		guid.Data2 = static_cast<WORD>(ByteConverter::Get<std::uint16_t, ByteOrder::big>(bytes, 4));
		guid.Data3 = static_cast<WORD>(ByteConverter::Get<std::uint16_t, ByteOrder::big>(bytes, 6));
		for (std::size_t index = 0; index < 8; index++) {
			guid.Data4[index] = bytes[8 + index];
		}

		return true;
	}


	// Whether the size that the size query of SetupDiGetDeviceInterfaceDetailW gave can hold the detail buffer. The query must have failed
	// for lack of a buffer, and the size must hold the fixed part of the detail structure (its cbSize field, which the code sets ahead of
	// the detail call). Otherwise the candidate is skipped.
	static bool DetailSizeUsable(bool queryFailedForSize, DWORD required) {
		return queryFailedForSize && required >= static_cast<DWORD>(offsetof(SP_DEVICE_INTERFACE_DETAIL_DATA_W, DevicePath));
	}
#endif


	// Opens the device. Returns ok when the device is open and up; an error otherwise, and the link stays closed. Returns busy while an
	// earlier release still waits for its transfers.
	ResultStatus Open(const Settings& settings) {
		Close();
		if (release.Closing()) {
			return ResultStatus::busy;
		}

		inPipe = settings.inEndpoint;
		outPipe = settings.outEndpoint;
#if defined(_WIN32)
		GUID interfaceId{};
		if (!ParseGuid(settings.interfaceGuid, interfaceId)) {
			return ResultStatus::invalidParameter;
		}

		std::wstring path;
		ResultStatus found = FindPath(interfaceId, settings.serial, path);
		if (found != ResultStatus::ok) {
			return found;
		}

		device = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OVERLAPPED, nullptr);
		if (device == INVALID_HANDLE_VALUE) {
			device = INVALID_HANDLE_VALUE;
			return ResultStatus::deviceOrResourceBusy;
		}

		if (!WinUsb_Initialize(device, &usb)) {
			usb = nullptr;
			Shut(ReleaseWait::None);
			return ResultStatus::ioError;
		}

		// Every write ends with a short packet: a write that is a whole number of packets is closed by a zero-length packet, so the
		// device's OUT transfer of several packets completes with it. The policy value is ValueLength bytes at Value (winusb.h).
		UCHAR shortPacketTerminate = TRUE;
		if (!WinUsb_SetPipePolicy(usb, outPipe, SHORT_PACKET_TERMINATE, sizeof(shortPacketTerminate), &shortPacketTerminate)) {
			// usb is valid here, so Shut frees it with the device, as it frees the events below.
			Shut(ReleaseWait::None);
			return ResultStatus::ioError;
		}

		if (!CreateEvents()) {
			// The device and the events that were made are freed by Shut; no transfer is in flight yet.
			Shut(ReleaseWait::None);
			return ResultStatus::ioError;
		}
#else
		if (libusb_init(&context) != 0) {
			context = nullptr;
			return ResultStatus::ioError;
		}

		libusb_device** devices = nullptr;
		ssize_t count = libusb_get_device_list(context, &devices);
		ResultStatus result = ResultStatus::notFound;
		for (ssize_t index = 0; index < count && handle == nullptr; index++) {
			libusb_device_descriptor descriptor{};
			if (libusb_get_device_descriptor(devices[index], &descriptor) != 0) {
				continue;
			}

			if (descriptor.idVendor != settings.vendorId || descriptor.idProduct != settings.productId) {
				continue;
			}

			libusb_device_handle* opened = nullptr;
			if (libusb_open(devices[index], &opened) != 0) {
				result = ResultStatus::deviceOrResourceBusy;
				continue;
			}

			if (!SerialOfHandle(opened, descriptor.iSerialNumber, settings.serial)) {
				libusb_close(opened);
				continue;
			}

			if (libusb_claim_interface(opened, settings.interfaceNumber) != 0) {
				libusb_close(opened);
				result = ResultStatus::deviceOrResourceBusy;
				continue;
			}

			handle = opened;
			interfaceNumber = settings.interfaceNumber;
			result = ResultStatus::ok;
		}

		libusb_free_device_list(devices, 1);
		if (handle == nullptr) {
			Shut(ReleaseWait::None);
			return result;
		}

		if (!AllocateTransfers()) {
			// The transfers that were made are freed by Shut; no transfer is in flight yet.
			Shut(ReleaseWait::None);
			return ResultStatus::outOfMemory;
		}
#endif
		portOpen = true;
		sink.Report(true);
		StartReads();
		if (!portOpen) {
			return ResultStatus::ioError;
		}

		return ResultStatus::ok;
	}


	// Closes the device. Waits up to 200 ms for the transfers in flight; one still in flight after that is released by Poll. Reports down
	// when it was up.
	void Close() {
		bool wasOpen = portOpen;
		Shut(ReleaseWait::Bounded);
		if (wasOpen) {
			sink.Report(false);
		}
	}


	bool IsOpen() const {
		return portOpen;
	}


	// The stack gives its sink when it is built, which may be after Open. A stack starts with its link down, so a link that is up
	// reports it into the sink at once.
	void SetStateSink(StateSink value) {
		sink = value;
		if (IsOpen()) {
			sink.Report(true);
		}
	}


	// Feeds the bytes that have arrived, up to the receiver's room, over as many completed reads as it takes, and submits each read again
	// once its bytes are fed. Submits a filling write when a transfer slot has become free. Never waits.
	void Poll(Receiver receiver) {
		ReleaseLayer layer(*this);
		release.Finish(layer, ReleaseWait::None);
		if (!portOpen) {
			return;
		}

		Pump();
		TakeWrites();
		SubmitFilling();
		FeedReads(receiver);
	}


	// Copies as much of the bytes as fits into the filling write, and submits it when a transfer slot is free. Returns how many bytes it
	// took, which is zero only when nothing fits: the filling buffer is full and no transfer slot is free.
	Result<std::size_t> Write(std::span<const uint8> bytes) {
		if (!portOpen || bytes.empty()) {
			return std::size_t{0};
		}

		Pump();
		TakeWrites();
		SubmitFilling();
		if (!portOpen) {
			return std::size_t{0};
		}

		std::size_t room = writeBytes - writeFilled;
		if (room == 0) {
			return std::size_t{0};
		}

		std::size_t count = bytes.size() < room ? bytes.size() : room;
		std::uint8_t* filling = writeBuffers.data() + FillingSlot() * writeBytes + writeFilled;
		for (std::size_t index = 0; index < count; index++) {
			filling[index] = bytes[index];
		}

		writeFilled += count;
		SubmitFilling();
		return count;
	}


	// Waits up to the given time for a transfer to complete. It returns at once when a completed read has not been fed yet, and when the
	// link has no transfer in flight it sleeps for the time. The caller polls the link after it returns.
	void WaitForActivity(uint32 milliseconds) {
		if (ReadWaiting()) {
			return;
		}

		if (!TransfersInFlight()) {
			std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds));
			return;
		}

		WaitTransfers(milliseconds);
	}


private:
	// Handles the transfers that finished (Linux). Windows completes them through GetOverlappedResult, so there is nothing to do.
	void Pump() {
#if defined(_WIN32)
#else
		if (context == nullptr) {
			return;
		}

		timeval wait{};
		libusb_handle_events_timeout_completed(context, &wait, nullptr);
#endif
	}


	// Feeds the bytes of the completed reads, in ring order, to the receiver while it has room. A read whose bytes are all fed is submitted
	// again, and the next read becomes the head. Closes the device when a read fails.
	void FeedReads(Receiver receiver) {
		while (portOpen) {
			if (!readHeadReady && !TakeReadHead()) {
				return;
			}

			if (readAvailable > 0) {
				std::size_t room = receiver.Room();
				if (room == 0) {
					return;
				}

				std::size_t take = readAvailable < room ? readAvailable : room;
				receiver.Feed(std::span<const uint8>(readBuffers.data() + readHead * readBytes + readOffset, take));
				readOffset += take;
				readAvailable -= take;
				if (readAvailable > 0) {
					return;
				}
			}

			readHeadReady = false;
			StartRead(readHead);
			readHead = (readHead + 1) % readCount;
		}
	}


	// Takes the head read when it has completed, and makes its bytes available to FeedReads. Returns false while it is still in flight.
	bool TakeReadHead() {
		std::size_t length = 0;
		if (!ReadHeadDone(length)) {
			return false;
		}

		readOffset = 0;
		readAvailable = length;
		readHeadReady = true;
		return true;
	}


	// Whether a read has completed for the link's head, which is the state WaitForActivity returns at once for. Not the same as a read
	// that is fed: the head is only fed once it is taken.
	bool ReadWaiting() const {
		return portOpen && (readHeadReady || ReadHeadArrived());
	}


	// Takes the oldest write that completed, so that its slot counts as free. Returns false while the oldest write is still in flight.
	void TakeWrites() {
		while (portOpen && writeInFlight > 0 && WriteHeadDone()) {
			writeHead = (writeHead + 1) % writeRing;
			writeInFlight--;
		}
	}


	// Submits the filling write when it holds bytes and a transfer slot is free. Closes the device when the write does not start.
	void SubmitFilling() {
		if (!portOpen || writeFilled == 0 || writeInFlight >= writeCount) {
			return;
		}

		if (!StartWrite(FillingSlot(), writeFilled)) {
			return;
		}

		writeInFlight++;
		writeFilled = 0;
	}


	// The write ring slot of the filling buffer: the slot after the writes in flight.
	std::size_t FillingSlot() const {
		return (writeHead + writeInFlight) % writeRing;
	}


	// Starts the reads of the ring, in order, at Open. The first read that does not start closes the device.
	void StartReads() {
		for (std::size_t slot = 0; slot < readCount; slot++) {
			if (!StartRead(slot)) {
				return;
			}
		}
	}


	// Cancels the transfers in flight. Their completion is seen later through TransfersInFlight.
	void CancelTransfers() {
#if defined(_WIN32)
		if (usb != nullptr) {
			WinUsb_AbortPipe(usb, inPipe);
			WinUsb_AbortPipe(usb, outPipe);
		}
#else
		for (AsyncTransfer& async : readAsync) {
			if (async.inFlight) {
				libusb_cancel_transfer(async.transfer);
			}
		}

		for (AsyncTransfer& async : writeAsync) {
			if (async.inFlight) {
				libusb_cancel_transfer(async.transfer);
			}
		}
#endif
	}


	// Whether a transfer is still in flight when this is called. Never waits.
	bool TransfersInFlight() const {
#if defined(_WIN32)
		for (const OVERLAPPED& overlapped : readOverlapped) {
			if (!HasOverlappedIoCompleted(&overlapped)) {
				return true;
			}
		}

		for (const OVERLAPPED& overlapped : writeOverlapped) {
			if (!HasOverlappedIoCompleted(&overlapped)) {
				return true;
			}
		}

		return false;
#else
		for (const AsyncTransfer& async : readAsync) {
			if (async.inFlight) {
				return true;
			}
		}

		for (const AsyncTransfer& async : writeAsync) {
			if (async.inFlight) {
				return true;
			}
		}

		return false;
#endif
	}


	// Waits up to the given time for a transfer in flight to complete. Zero does not wait. Handles the completions that are ready.
	void WaitTransfers(uint32 milliseconds) {
#if defined(_WIN32)
		std::array<HANDLE, readCount + writeRing> waitFor{};
		std::size_t count = 0;
		for (std::size_t slot = 0; slot < readCount; slot++) {
			if (!HasOverlappedIoCompleted(&readOverlapped[slot])) {
				waitFor[count] = readEvents[slot];
				count++;
			}
		}

		for (std::size_t slot = 0; slot < writeRing; slot++) {
			if (!HasOverlappedIoCompleted(&writeOverlapped[slot])) {
				waitFor[count] = writeEvents[slot];
				count++;
			}
		}

		if (count > 0) {
			WaitForMultipleObjects(static_cast<DWORD>(count), waitFor.data(), FALSE, milliseconds);
		}
#else
		if (context == nullptr) {
			return;
		}

		timeval wait{};
		Ticks::Split split = Ticks::SplitMs(milliseconds);
		wait.tv_sec = static_cast<time_t>(split.seconds);
		wait.tv_usec = static_cast<suseconds_t>(split.microseconds);
		libusb_handle_events_timeout_completed(context, &wait, nullptr);
#endif
	}


	// Frees the device and its handles. Called only when no transfer is in flight. The ring positions go back to the start.
	void FreeHandles() {
#if defined(_WIN32)
		if (usb != nullptr) {
			WinUsb_Free(usb);
			usb = nullptr;
		}

		if (device != INVALID_HANDLE_VALUE) {
			CloseHandle(device);
			device = INVALID_HANDLE_VALUE;
		}

		for (HANDLE& event : readEvents) {
			if (event != nullptr) {
				CloseHandle(event);
				event = nullptr;
			}
		}

		for (HANDLE& event : writeEvents) {
			if (event != nullptr) {
				CloseHandle(event);
				event = nullptr;
			}
		}
#else
		for (AsyncTransfer& async : readAsync) {
			if (async.transfer != nullptr) {
				libusb_free_transfer(async.transfer);
				async.transfer = nullptr;
			}

			async.inFlight = false;
			async.arrived = false;
		}

		for (AsyncTransfer& async : writeAsync) {
			if (async.transfer != nullptr) {
				libusb_free_transfer(async.transfer);
				async.transfer = nullptr;
			}

			async.inFlight = false;
			async.arrived = false;
		}

		if (handle != nullptr) {
			libusb_release_interface(handle, interfaceNumber);
			libusb_close(handle);
			handle = nullptr;
		}

		if (context != nullptr) {
			libusb_exit(context);
			context = nullptr;
		}
#endif
		readHead = 0;
		readHeadReady = false;
		readOffset = 0;
		readAvailable = 0;
		writeHead = 0;
		writeInFlight = 0;
		writeFilled = 0;
	}


	// Stops the link: no more transfers, and the handles are freed once no transfer is in flight, waiting as the wait allows. Does not report.
	void Shut(ReleaseWait wait) {
		portOpen = false;
		readHeadReady = false;
		readOffset = 0;
		readAvailable = 0;
		writeFilled = 0;
		ReleaseLayer layer(*this);
		release.Begin(layer);
		release.Finish(layer, wait);
	}


	// Closes the device from an I/O path. It cancels the transfers in flight and does not wait: Poll releases the device once they have
	// completed. Reports down when it was up.
	void Abort() {
		bool wasOpen = portOpen;
		Shut(ReleaseWait::None);
		if (wasOpen) {
			sink.Report(false);
		}
	}


#if defined(_WIN32)
	static int HexValue(char symbol) {
		if (symbol >= '0' && symbol <= '9') {
			return symbol - '0';
		}

		if (symbol >= 'a' && symbol <= 'f') {
			return symbol - 'a' + 10;
		}

		if (symbol >= 'A' && symbol <= 'F') {
			return symbol - 'A' + 10;
		}

		return -1;
	}


	// Finds the path of the first interface with the GUID whose USB device has the wanted serial.
	static ResultStatus FindPath(const GUID& interfaceId, const std::string& serial, std::wstring& path) {
		HDEVINFO set = SetupDiGetClassDevsW(&interfaceId, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
		if (set == INVALID_HANDLE_VALUE) {
			return ResultStatus::ioError;
		}

		ResultStatus result = ResultStatus::notFound;
		for (DWORD index = 0;; index++) {
			SP_DEVICE_INTERFACE_DATA interfaceData{};
			interfaceData.cbSize = sizeof(interfaceData);
			if (!SetupDiEnumDeviceInterfaces(set, nullptr, &interfaceId, index, &interfaceData)) {
				break;
			}

			SP_DEVINFO_DATA deviceData{};
			deviceData.cbSize = sizeof(deviceData);
			DWORD required = 0;
			bool queryFailedForSize = !SetupDiGetDeviceInterfaceDetailW(set, &interfaceData, nullptr, 0, &required, nullptr) && GetLastError() == ERROR_INSUFFICIENT_BUFFER;
			if (!DetailSizeUsable(queryFailedForSize, required)) {
				continue;
			}

			std::vector<BYTE> storage(required);
			SP_DEVICE_INTERFACE_DETAIL_DATA_W* detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(storage.data());
			detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
			if (!SetupDiGetDeviceInterfaceDetailW(set, &interfaceData, detail, required, nullptr, &deviceData)) {
				continue;
			}

			if (!SerialMatches(serial, SerialOfNode(deviceData.DevInst))) {
				continue;
			}

			path = detail->DevicePath;
			result = ResultStatus::ok;
			break;
		}

		SetupDiDestroyDeviceInfoList(set);
		return result;
	}


	// The serial number of the USB device above an interface node: the last part of the parent's device ID, after its last backslash.
	static std::string SerialOfNode(DEVINST node) {
		DEVINST parent = 0;
		if (CM_Get_Parent(&parent, node, 0) != CR_SUCCESS) {
			return std::string();
		}

		wchar_t parentId[MAX_DEVICE_ID_LEN] = {};
		if (CM_Get_Device_IDW(parent, parentId, MAX_DEVICE_ID_LEN, 0) != CR_SUCCESS) {
			return std::string();
		}

		std::wstring text(parentId);
		std::size_t slash = text.rfind(L'\\');
		if (slash == std::wstring::npos) {
			return std::string();
		}

		std::string serialText;
		for (std::size_t index = slash + 1; index < text.size(); index++) {
			serialText.push_back(static_cast<char>(text[index]));
		}

		return serialText;
	}


	// Creates the event of every transfer slot, manual-reset and not signaled. False when one could not be made.
	bool CreateEvents() {
		for (HANDLE& event : readEvents) {
			event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
			if (event == nullptr) {
				return false;
			}
		}

		for (HANDLE& event : writeEvents) {
			event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
			if (event == nullptr) {
				return false;
			}
		}

		return true;
	}


	// Whether the head read has completed, and its length. Closes the device when the read failed.
	bool ReadHeadDone(std::size_t& length) {
		DWORD got = 0;
		if (!WinUsb_GetOverlappedResult(usb, &readOverlapped[readHead], &got, FALSE)) {
			if (GetLastError() != ERROR_IO_INCOMPLETE) {
				Abort();
			}

			return false;
		}

		length = static_cast<std::size_t>(got);
		return true;
	}


	bool ReadHeadArrived() const {
		return HasOverlappedIoCompleted(&readOverlapped[readHead]) != FALSE;
	}


	// Whether the oldest write has completed. Closes the device when it failed.
	bool WriteHeadDone() {
		DWORD sent = 0;
		if (!WinUsb_GetOverlappedResult(usb, &writeOverlapped[writeHead], &sent, FALSE)) {
			if (GetLastError() != ERROR_IO_INCOMPLETE) {
				Abort();
			}

			return false;
		}

		return true;
	}


	// Submits a read of the ring slot. Closes the device when it does not start.
	bool StartRead(std::size_t slot) {
		ResetEvent(readEvents[slot]);
		readOverlapped[slot] = OVERLAPPED{};
		readOverlapped[slot].hEvent = readEvents[slot];
		if (!WinUsb_ReadPipe(usb, inPipe, readBuffers.data() + slot * readBytes, static_cast<ULONG>(readBytes), nullptr, &readOverlapped[slot]) && GetLastError() != ERROR_IO_PENDING) {
			Abort();
			return false;
		}

		return true;
	}


	// Submits the first count bytes of the ring slot as a write. Closes the device when it does not start.
	bool StartWrite(std::size_t slot, std::size_t count) {
		ResetEvent(writeEvents[slot]);
		writeOverlapped[slot] = OVERLAPPED{};
		writeOverlapped[slot].hEvent = writeEvents[slot];
		if (!WinUsb_WritePipe(usb, outPipe, writeBuffers.data() + slot * writeBytes, static_cast<ULONG>(count), nullptr, &writeOverlapped[slot]) && GetLastError() != ERROR_IO_PENDING) {
			Abort();
			return false;
		}

		return true;
	}
#else
	// Reads the serial number of an open device and compares it with the wanted one. An empty wanted serial matches any device.
	static bool SerialOfHandle(libusb_device_handle* opened, std::uint8_t index, const std::string& wanted) {
		if (wanted.empty()) {
			return true;
		}

		std::array<unsigned char, 256> text{};
		int length = libusb_get_string_descriptor_ascii(opened, index, text.data(), static_cast<int>(text.size()));
		if (length <= 0) {
			return false;
		}

		std::string found(reinterpret_cast<const char*>(text.data()), static_cast<std::size_t>(length));
		return SerialMatches(wanted, found);
	}


	// Allocates the transfer of every ring slot. False when one could not be made.
	bool AllocateTransfers() {
		for (AsyncTransfer& async : readAsync) {
			async.transfer = libusb_alloc_transfer(0);
			if (async.transfer == nullptr) {
				return false;
			}
		}

		for (AsyncTransfer& async : writeAsync) {
			async.transfer = libusb_alloc_transfer(0);
			if (async.transfer == nullptr) {
				return false;
			}
		}

		return true;
	}


	// Whether the head read has completed, and its length. Closes the device when the read failed.
	bool ReadHeadDone(std::size_t& length) {
		AsyncTransfer& async = readAsync[readHead];
		if (!async.arrived) {
			return false;
		}

		async.arrived = false;
		if (async.status != static_cast<int>(LIBUSB_TRANSFER_COMPLETED)) {
			Abort();
			return false;
		}

		length = static_cast<std::size_t>(async.length);
		return true;
	}


	bool ReadHeadArrived() const {
		return readAsync[readHead].arrived;
	}


	// Whether the oldest write has completed. Closes the device when it failed.
	bool WriteHeadDone() {
		AsyncTransfer& async = writeAsync[writeHead];
		if (!async.arrived) {
			return false;
		}

		async.arrived = false;
		if (async.status != static_cast<int>(LIBUSB_TRANSFER_COMPLETED)) {
			Abort();
			return false;
		}

		return true;
	}


	// Submits a read of the ring slot. Closes the device when it does not start.
	bool StartRead(std::size_t slot) {
		AsyncTransfer& async = readAsync[slot];
		libusb_fill_bulk_transfer(async.transfer, handle, inPipe, readBuffers.data() + slot * readBytes, static_cast<int>(readBytes), &OnTransferDone, &async, 0);
		async.inFlight = true;
		async.arrived = false;
		if (libusb_submit_transfer(async.transfer) != 0) {
			async.inFlight = false;
			Abort();
			return false;
		}

		return true;
	}


	// Submits the first count bytes of the ring slot as a write. Closes the device when it does not start.
	bool StartWrite(std::size_t slot, std::size_t count) {
		AsyncTransfer& async = writeAsync[slot];
		libusb_fill_bulk_transfer(async.transfer, handle, outPipe, writeBuffers.data() + slot * writeBytes, static_cast<int>(count), &OnTransferDone, &async, 0);
		// A write of a whole number of packets is closed by a zero-length packet, as the Windows path's short-packet policy does. The fill
		// helper leaves flags alone, so the flag is set here. libusb supports it on Linux only, the only platform this branch builds for.
		async.transfer->flags = static_cast<uint8_t>(LIBUSB_TRANSFER_ADD_ZERO_PACKET);
		async.inFlight = true;
		async.arrived = false;
		if (libusb_submit_transfer(async.transfer) != 0) {
			async.inFlight = false;
			Abort();
			return false;
		}

		return true;
	}


	// The transfer callback of every transfer: the transfer's buffer is the link's own, and the result is kept until Poll or Write takes it.
	static void LIBUSB_CALL OnTransferDone(libusb_transfer* transfer) {
		AsyncTransfer* async = static_cast<AsyncTransfer*>(transfer->user_data);
		async->inFlight = false;
		async->arrived = true;
		async->status = static_cast<int>(transfer->status);
		async->length = transfer->actual_length;
	}
#endif
};

}
