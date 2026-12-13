#include <IRQ/DeviceIrq.h>
#include <BSP.h>


#if defined(VHAL_BENCH_USB)
// The USB device controller's interrupt. The adapter serves every USBD event in IrqHandler(), and the bench enables this line in
// BSP::InitUsb(). The NOR test does not contain this file's handlers.
extern "C" void USBD_IRQHandler(void) {
	BSP::usbAdapter.IrqHandler();
}


// The POWER part of the POWER_CLOCK vector: USB detect, USB power ready and USB removed. The clock events of this vector are not used.
extern "C" void POWER_CLOCK_IRQHandler(void) {
	BSP::usbAdapter.PowerIrqHandler();
}
#endif
