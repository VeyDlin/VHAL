// Size probe of the F1 DMA, power and RTC adapters: one translation unit for the Cortex-M3 of the F103, with the CMSIS headers of the
// part. The probe calls each member of the three adapters, so the code of the port is in the object. The size tool prints its
// text and its data and bss, which is the RAM the adapters take.
#include <VHALConfig.h>
#include <Adapter/Port/STM32/Platform.h>
#include <Adapter/Port/STM32/F1/DMAAdapterF1.h>
#include <Adapter/Port/STM32/F1/PowerAdapterF1.h>
#include <Adapter/Port/STM32/F1/RTCAdapterF1.h>


namespace {


DMAAdapterF1 dma(DMA1, 4);
PowerAdapterF1 power(PWR);
RTCAdapterF1 rtc(RTC, 32768);
uint8 sourceBuffer[4];
uint8 targetBuffer[4];


}


ResultStatus SizeDmaPowerRtcF1Probe() {
	DMAAdapterF1::Parameters dmaParameters;
	dmaParameters.peripheral = DMAAdapterF1::Peripheral::Usart1Tx;
	dmaParameters.direction = DMAAdapterF1::Direction::MemoryToPeripheral;
	dmaParameters.addressMode = DMAAdapterF1::AddressMode::IncrementingToFixed;
	dmaParameters.circularMode = true;
	ResultStatus status = dma.SetParameters(dmaParameters);
	status = dma.Start(sourceBuffer, targetBuffer, 4);
	status = dma.Stop();
	status = dma.GetStatus();
	dma.IrqHandler();

	status = power.SetParameters({ });
	status = power.EnterLowPower(PowerAdapterF1::Mode::Sleep);
	status = power.EnterLowPower(PowerAdapterF1::Mode::StopMainRegulator);
	status = power.EnterLowPower(PowerAdapterF1::Mode::StopLowPowerRegulator);
	status = power.EnterLowPower(PowerAdapterF1::Mode::Standby);
	status = power.EnableWakeupPin(PowerAdapterF1::WakeupPin::WKUP1, PowerAdapterF1::Edge::Rising);
	status = power.DisableWakeupPin(PowerAdapterF1::WakeupPin::WKUP1);
	power.ClearResetCause();
	static_cast<void>(power.GetWakeupPin());
	status = power.EnableVoltageMonitor(PowerAdapterF1::Threshold::V2_9);
	status = power.DisableVoltageMonitor();
	static_cast<void>(power.IsVoltageLow());
	power.IrqHandler();

	status = rtc.SetParameters({ });
	RTCAdapterF1::DateTime dateTime;
	dateTime.year = 2024;
	dateTime.month = 3;
	dateTime.day = 15;
	status = rtc.SetDateTime(dateTime);
	static_cast<void>(rtc.GetDateTime());
	RTCAdapterF1::Alarm alarm;
	alarm.time = dateTime;
	status = rtc.SetAlarm(0, alarm);
	status = rtc.DisableAlarm(0);
	status = rtc.SetWakeupTimer(1000);
	status = rtc.DisableWakeupTimer();
	status = rtc.WriteBackupRegister(0, 1U);
	static_cast<void>(rtc.ReadBackupRegister(0));
	rtc.IrqHandler();

	return status;
}
