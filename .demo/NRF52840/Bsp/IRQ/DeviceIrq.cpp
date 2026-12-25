#include <Irq/DeviceIrq.h>
#include <Bsp.h>


#if defined(VHAL_BENCH_USB) || defined(VHAL_RING_STORE_DOWNLOAD) || defined(VHAL_USB_NETWORK)
// The USB device controller's interrupt. The adapter serves every USBD event in IrqHandler(), and the USB demos enable this line in
// Bsp::InitUsb(). The NOR test and the ring store do not contain this file's handlers.
extern "C" void USBD_IRQHandler(void) {
	Bsp::usbAdapter.IrqHandler();
}


// The POWER part of the POWER_CLOCK vector: USB detect, USB power ready and USB removed. The clock events of this vector are not used.
extern "C" void POWER_CLOCK_IRQHandler(void) {
	Bsp::usbAdapter.PowerIrqHandler();
}
#endif
