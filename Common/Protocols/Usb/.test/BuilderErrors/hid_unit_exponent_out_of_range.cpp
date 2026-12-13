// expect: unit exponent is -8 to 7
#include <Protocols/Usb/Class/Hid/UsbHidReportBuilder.h>

using Report = UsbHidReportDescriptor<+[] {
	return UsbHidReportBuilder()
		.UsagePage(0x01)
		.UnitExponent(8)
		.Usage(0x06)
		.Collection(UsbHidCollection::Application)
		.ReportSize(8)
		.ReportCount(1)
		.Input(UsbHidFlags::Data)
		.EndCollection();
}>;

static_assert(Report::Info.reportCount == 1);
