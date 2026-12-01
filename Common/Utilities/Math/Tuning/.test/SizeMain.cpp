#include <System/System.h>


// The program's entry of the tuning rule size probes: it calls SizeRun, which each probe defines, on inputs the compiler cannot fold.
// The same entry is linked with every probe and with the baseline, so the baseline cancels in the table. The entry also defines the
// abort that the rules reach through SystemAssert: the probes link without a port, and the stub is in every image alike.
float SizeRun(float target, float dt);


volatile float sizeTarget = 1.0f;
volatile float sizeTick = 0.001f;


void System::Abort(const char* message, const char* file, uint32 line) {
	(void)message;
	(void)file;
	(void)line;
	while (true) {
	}
}


int main() {
	float result = SizeRun(sizeTarget, sizeTick);
	return result > 1000.0f ? 1 : 0;
}
