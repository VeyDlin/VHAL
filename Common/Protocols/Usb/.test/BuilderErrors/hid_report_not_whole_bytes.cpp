// expect: a report is not a whole number of bytes
#include <Protocols/Usb/Class/Hid/UsbHidReportBuilder.h>

using Report = UsbHidReportDescriptor<+[] {
	return UsbHidReportBuilder()
		.UsagePage(0x01)
		.Usage(0x06)
		.Collection(UsbHidCollection::Application)
		.ReportSize(1)
		.ReportCount(12)
		.Input(UsbHidFlags::Data)
		.EndCollection();
}>;

static_assert(Report::Info.reportCount == 1);
