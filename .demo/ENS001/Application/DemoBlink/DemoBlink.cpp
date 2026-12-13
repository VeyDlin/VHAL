#include "DemoBlink.h"


namespace DemoBlink {

void Run() {
	AGpio led(CMSDK_GPIO, Pin::Led);
	led.SetParameters({ AGpio::Mode::Output });

	while (true) {
		led.Toggle();
		System::DelayMs(500);
	}
}

}
