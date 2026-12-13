// expect: ReportSize and ReportCount are set before an Input, Output or Feature item
#include <Protocols/Usb/Class/Hid/UsbHidReportBuilder.h>

using Report = UsbHidReportDescriptor<+[] {
	return UsbHidReportBuilder()
		.UsagePage(0x01)
		.Usage(0x06)
		.Collection(UsbHidCollection::Application)
		.Input(UsbHidFlags::Data)
		.EndCollection();
}>;

static_assert(Report::Info.reportCount == 1);
