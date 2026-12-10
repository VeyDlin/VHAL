#pragma once
#include <Adapter/BLEAdapter.h>
#include <Protocols/BLE/HID/HidReportMap.h>
#include <array>


// Citations of the old nRF8001 driver (`nRF8001.h`, `BLE*.h`, `utility/...`) refer to it as it was at commit d693b65, before it was removed.
//
// Consumer control over HID over GATT: one 16-bit usage of the Consumer page (0x0C), as a media key sends it. The report is the usage, little-endian,
// as the old nRF8001 driver's multimedia report carries it (BLEMultimedia.h, a 2-byte report). Usages 0x0001 to 0x03FF are the ones the report
// range takes; 0 is the released state, and Press() refuses it.
//
// Press() sends the usage and the host sees it down. Only one usage is down at a time, so a second Press() replaces the first. Release() sends 0.
// A refused notification leaves the usage as the last one the host received.
class BleConsumerControl {
public:
	static constexpr uint16 maxUsage = 0x03FF;


private:
	BLEAdapter& ble;
	HidConsumerControlInputReport& input;
	uint16 usage = 0;


public:
	BleConsumerControl(BLEAdapter& adapter, HidConsumerControlInputReport& inputReport)
		: ble(adapter), input(inputReport) { }


	// Presses the usage. invalidParameter for 0 and for a usage above maxUsage.
	ResultStatus Press(uint16 consumerUsage) {
		if (consumerUsage == 0 || consumerUsage > maxUsage) {
			return ResultStatus::invalidParameter;
		}

		return Send(consumerUsage);
	}


	// Releases the usage that is down.
	ResultStatus Release() {
		return Send(0);
	}


	uint16 Usage() const {
		return usage;
	}


private:
	ResultStatus Send(uint16 value) {
		uint16 previous = usage;
		usage = value;
		std::array<uint8, HidReportLengths::consumerControlInput> report = {
			static_cast<uint8>(value & 0xFF),
			static_cast<uint8>(value >> 8)
		};
		ResultStatus status = input.Send(ble, report);
		if (status != ResultStatus::ok) {
			usage = previous;
		}

		return status;
	}
};
