#include <IRQ/DeviceIrq.h>
#include <BSP.h>


// The OTG FS controller raises all its interrupts on this one vector. The adapter serves the whole controller from it.
extern "C" void OTG_FS_IRQHandler(void) {
	BSP::usbAdapter.IrqHandler();
}
