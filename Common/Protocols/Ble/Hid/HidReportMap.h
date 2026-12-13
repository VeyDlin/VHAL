#pragma once
#include <Protocols/Ble/Hid/HidReport.h>
#include <Protocols/Usb/Class/Hid/UsbHidReportBuilder.h>


// The report IDs of the device's reports. The map carries the ID in its items, and each Report characteristic carries it in its Report
// Reference descriptor (HidReport.h). The references do not give IDs, so the values are chosen here; any non-zero values work.
struct HidReportIds {
	static constexpr uint8 keyboard = 1;
	static constexpr uint8 mouse = 2;
	static constexpr uint8 consumerControl = 3;
};


// The length of each report's data on the air: the report without its ID byte, which HID over GATT carries in the descriptor. The
// static_asserts below check every length against the descriptor the builder writes.
struct HidReportLengths {
	static constexpr uint16 keyboardInput = 8;
	static constexpr uint16 keyboardOutput = 1;
	static constexpr uint16 mouseInput = 4;
	static constexpr uint16 consumerControlInput = 2;
};


// The report items of each device, written with UsbHidReportBuilder. Each device is the USB boot device of UsbHidReportBuilder (BootKeyboard,
// BootMouse, ConsumerControl) with the report ID set right after its Application collection, so the items are the same and only the ID
// is new. The check in the BLE HID tests compares each map with the builder's output.
struct HidReportItems {
	static constexpr UsbHidReportBuilder& AppendKeyboard(UsbHidReportBuilder& builder) {
		builder.UsagePage(0x01).Usage(0x06).Collection(UsbHidCollection::Application)
			.ReportId(HidReportIds::keyboard)
			.UsagePage(0x07).UsageMinimum(0xE0).UsageMaximum(0xE7)
			.LogicalMinimum(0).LogicalMaximum(1).ReportSize(1).ReportCount(8).Input(UsbHidFlags::Data | UsbHidFlags::Variable)
			.ReportCount(1).ReportSize(8).Input(UsbHidFlags::Constant)
			.ReportCount(5).ReportSize(1).UsagePage(0x08).UsageMinimum(1).UsageMaximum(5).Output(UsbHidFlags::Data | UsbHidFlags::Variable)
			.ReportCount(1).ReportSize(3).Output(UsbHidFlags::Constant)
			.ReportCount(6).ReportSize(8).LogicalMinimum(0).LogicalMaximum(255).UsagePage(0x07).UsageMinimum(0).UsageMaximum(255)
			.Input(UsbHidFlags::ArrayFlag)
			.EndCollection();
		return builder;
	}


	static constexpr UsbHidReportBuilder& AppendMouse(UsbHidReportBuilder& builder) {
		builder.UsagePage(0x01).Usage(0x02).Collection(UsbHidCollection::Application)
			.ReportId(HidReportIds::mouse)
			.Usage(0x01).Collection(UsbHidCollection::Physical)
			.UsagePage(0x09).UsageMinimum(1).UsageMaximum(3)
			.LogicalMinimum(0).LogicalMaximum(1).ReportCount(3).ReportSize(1).Input(UsbHidFlags::Data | UsbHidFlags::Variable)
			.ReportCount(1).ReportSize(5).Input(UsbHidFlags::Constant)
			.UsagePage(0x01).Usage(0x30).Usage(0x31).LogicalMinimum(-127).LogicalMaximum(127)
			.ReportSize(8).ReportCount(2).Input(UsbHidFlags::Variable | UsbHidFlags::Relative)
			.Usage(0x38).ReportCount(1).Input(UsbHidFlags::Variable | UsbHidFlags::Relative)
			.EndCollection()
			.EndCollection();
		return builder;
	}


	static constexpr UsbHidReportBuilder& AppendConsumerControl(UsbHidReportBuilder& builder) {
		builder.UsagePage(0x0C).Usage(0x01).Collection(UsbHidCollection::Application)
			.ReportId(HidReportIds::consumerControl)
			.LogicalMinimum(0).LogicalMaximum(0x03FF).UsageMinimum(0).UsageMaximum(0x03FF)
			.ReportSize(16).ReportCount(1).Input(UsbHidFlags::ArrayFlag)
			.EndCollection();
		return builder;
	}
};


// The items of the chosen devices, in the order keyboard, mouse, consumer control. A device that is not chosen has no items, so its
// report is not in the map. A map with no device does not compile, because the builder needs one report.
template<bool WithKeyboard, bool WithMouse, bool WithConsumerControl>
struct HidReportChain {
	static constexpr UsbHidReportBuilder Build() {
		UsbHidReportBuilder builder;
		if constexpr (WithKeyboard) {
			HidReportItems::AppendKeyboard(builder);
		}

		if constexpr (WithMouse) {
			HidReportItems::AppendMouse(builder);
		}

		if constexpr (WithConsumerControl) {
			HidReportItems::AppendConsumerControl(builder);
		}

		return builder;
	}
};


// The report map of the chosen devices. Descriptor::Bytes is the descriptor in flash, and Descriptor::Info has the report lengths.
template<bool WithKeyboard, bool WithMouse, bool WithConsumerControl>
class HidReportMap {
public:
	using Descriptor = UsbHidReportDescriptor<+[] { return HidReportChain<WithKeyboard, WithMouse, WithConsumerControl>::Build(); }>;
};


// The Report characteristics of the device classes, one type per report. Each is a HidReport, which the service holds.
using HidKeyboardInputReport = HidReport<HidReportLengths::keyboardInput, HidReportIds::keyboard, UsbHidReportType::Input>;
using HidKeyboardOutputReport = HidReport<HidReportLengths::keyboardOutput, HidReportIds::keyboard, UsbHidReportType::Output>;
using HidMouseInputReport = HidReport<HidReportLengths::mouseInput, HidReportIds::mouse, UsbHidReportType::Input>;
using HidConsumerControlInputReport = HidReport<HidReportLengths::consumerControlInput, HidReportIds::consumerControl, UsbHidReportType::Input>;


// The lengths above are the ones of the builder. A change to an item that moves a length fails here, before any test runs.
using HidAllReportsMap = HidReportMap<true, true, true>::Descriptor;
static_assert(HidAllReportsMap::Info.InputLength(HidReportIds::keyboard) - 1 == HidReportLengths::keyboardInput,
	"BLE HID: the keyboard input report is 8 bytes of data");
static_assert(HidAllReportsMap::Info.OutputLength(HidReportIds::keyboard) - 1 == HidReportLengths::keyboardOutput,
	"BLE HID: the keyboard output report is 1 byte of data");
static_assert(HidAllReportsMap::Info.InputLength(HidReportIds::mouse) - 1 == HidReportLengths::mouseInput,
	"BLE HID: the mouse input report is 4 bytes of data");
static_assert(HidAllReportsMap::Info.InputLength(HidReportIds::consumerControl) - 1 == HidReportLengths::consumerControlInput,
	"BLE HID: the consumer control input report is 2 bytes of data");
