#pragma once
#include <Adapter/BLEAdapter.h>
#include <Protocols/USB/Class/HID/USBHidReportBuilder.h>
#include <Utilities/Callback/Function.h>
#include <array>


// Citations of the old nRF8001 driver (`nRF8001.h`, `BLE*.h`, `utility/...`) refer to it as it was at commit d693b65, before it was removed.
//
// One Report characteristic (0x2A4D) of an HID over GATT device, with its Report Reference descriptor (0x2908). The descriptor's value is
// the report ID and then the report type (1 input, 2 output, 3 feature), as the old nRF8001 driver writes it (BLEHIDReportReferenceDescriptor.h)
// and ESP-IDF's ble_hidd.c adds it (report_id, then report_type). The value of the characteristic is the report without its ID byte,
// which is the length the template takes. Both the characteristic and the descriptor are Encrypted.
//
// An input report is sent with Send(): it stores the report and, when the peer has subscribed, notifies it. Before a subscription the
// report is stored and nothing is sent. Only one peer is tracked: the last change of subscription wins, as the service has no multiple hosts.
// onSubscription runs when the subscription changes.
//
// The characteristic and descriptor are registered in a service table, so the object must not move.
template<uint16 Length, uint8 ReportId, USBHidReportType Type>
class HidReport {
public:
	static constexpr uint16 reportUuid = 0x2A4D;
	static constexpr uint16 referenceUuid = 0x2908;

	// The Report Reference value, in flash: the ID, then the type.
	static constexpr std::array<uint8, 2> referenceValue = { ReportId, static_cast<uint8>(Type) };

	// Runs when the subscription changes, with true when the peer subscribed to notifications or indications. Runs in the BLE host task.
	Callback::Function<void(bool subscribed)> onSubscription;


private:
	BLEAdapter::CharacteristicStatic<Length> characteristic;
	BLEAdapter::Descriptor reference;
	bool subscribed = false;


public:
	explicit HidReport(BLEAdapter::Properties properties)
		: characteristic(BLEAdapter::Uuid(reportUuid), properties),
		reference(BLEAdapter::Uuid(referenceUuid), BLEAdapter::Descriptor::Permissions{ .read = true }, referenceValue.data(), 2) {
		characteristic.readSecurity = BLEAdapter::Security::Encrypted;
		characteristic.writeSecurity = BLEAdapter::Security::Encrypted;
		reference.readSecurity = BLEAdapter::Security::Encrypted;
		reference.writeSecurity = BLEAdapter::Security::Encrypted;
		characteristic.AddDescriptor(reference);
		characteristic.onSubscribe = [this](BLEAdapter::ConnectionHandle /*connection*/, bool notify, bool indicate) {
			subscribed = notify || indicate;
			if (onSubscription) {
				onSubscription(subscribed);
			}
		};
	}


	HidReport(const HidReport&) = delete;
	HidReport& operator=(const HidReport&) = delete;


	BLEAdapter::Characteristic& GetCharacteristic() {
		return characteristic;
	}


	bool IsSubscribed() const {
		return subscribed;
	}


	// Stores the report and, when the peer has subscribed, notifies it. A refused notification is returned, and the value stays stored.
	ResultStatus Send(BLEAdapter& ble, const std::array<uint8, Length>& report) {
		ResultStatus status = characteristic.SetValue(report.data(), Length);
		if (status != ResultStatus::ok || !subscribed) {
			return status;
		}

		return ble.Notify(characteristic);
	}
};
