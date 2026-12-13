// expect: reports with and without IDs cannot be mixed
#include <Protocols/Usb/Class/Hid/UsbHidReportBuilder.h>

using Report = UsbHidReportDescriptor<+[] {
	return UsbHidReportBuilder()
		.UsagePage(0x01)
		.Usage(0x06)
		.Collection(UsbHidCollection::Application)
		.ReportSize(8)
		.ReportCount(1)
		.Input(UsbHidFlags::Data)
		.ReportId(2)
		.Input(UsbHidFlags::Data)
		.EndCollection();
}>;

static_assert(Report::Info.reportCount == 2);
