// expect: a collection is not closed
#include <Protocols/Usb/Class/Hid/UsbHidReportBuilder.h>

using Report = UsbHidReportDescriptor<+[] {
	return UsbHidReportBuilder()
		.UsagePage(0x01)
		.Usage(0x06)
		.Collection(UsbHidCollection::Application)
		.ReportSize(8)
		.ReportCount(1)
		.Input(UsbHidFlags::Data);
}>;

static_assert(Report::Info.reportCount == 1);
