// expect: report ID 0 is reserved
#include <Protocols/Usb/Class/Hid/UsbHidReportBuilder.h>

using Report = UsbHidReportDescriptor<+[] {
	return UsbHidReportBuilder()
		.UsagePage(0x01)
		.Usage(0x06)
		.Collection(UsbHidCollection::Application)
		.ReportId(0)
		.ReportSize(8)
		.ReportCount(1)
		.Input(UsbHidFlags::Data)
		.EndCollection();
}>;

static_assert(Report::Info.reportCount == 1);
