// expect: a report is at most 64 bytes
#include <Protocols/Usb/Class/Hid/UsbHidReportBuilder.h>

using Report = UsbHidReportDescriptor<+[] {
	return UsbHidReportBuilder()
		.UsagePage(0xFF00)
		.Usage(0x01)
		.Collection(UsbHidCollection::Application)
		.ReportSize(8)
		.ReportCount(65)
		.Input(UsbHidFlags::Data)
		.EndCollection();
}>;

static_assert(Report::Info.reportCount == 1);
