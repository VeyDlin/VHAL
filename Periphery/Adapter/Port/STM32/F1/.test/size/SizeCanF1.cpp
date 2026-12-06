// Size probe of the F1 bxCAN adapter: one translation unit for the Cortex-M3 of the F103 medium density part, with the CMSIS
// headers of the part. The probe calls the members of the adapter, so the code of the port is in the object. The size tool
// prints its text and its data and bss, which is the RAM the adapter takes.
#include <VHALConfig.h>
#include <Adapter/Port/STM32/Platform.h>
#include <Adapter/Port/STM32/F1/CANAdapterF1.h>


namespace {


CANAdapterF1 can(CAN1, 36000000U);


}


ResultStatus SizeCanF1Probe() {
	CANAdapterF1::Parameters parameters;
	parameters.nominalBitrate = 500000;
	parameters.mode = CANAdapterF1::Mode::Normal;
	ResultStatus status = can.SetParameters(parameters);

	CANAdapterF1::Filter filter;
	filter.id = 0x100;
	filter.mask = 0x7FF;
	status = can.SetFilter(0, filter);
	status = can.ClearFilter(0);

	status = can.Start();

	CANAdapterF1::Frame frame;
	frame.id = 0x123;
	frame.length = 2;
	status = can.Send(frame);
	static_cast<void>(can.CanSend());
	static_cast<void>(can.Receive());
	static_cast<void>(can.GetBusState());
	static_cast<void>(can.GetErrorCounters());
	static_cast<void>(can.GetFilterCount(false));
	status = can.RecoverFromBusOff();
	can.IrqHandler();
	status = can.Stop();

	return status;
}
