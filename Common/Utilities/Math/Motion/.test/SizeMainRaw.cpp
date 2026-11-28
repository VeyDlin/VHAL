// The program's entry of the Cortex-M0+ motion size probes: it calls SizeRunRaw, which each probe defines, on raw inputs of IQ<24> that the
// compiler cannot fold. The same entry is linked with every probe and with the baseline, so the baseline cancels in the table.
#include <Utilities/DataTypes.h>


int32 SizeRunRaw(int32 targetRaw, int32 dtRaw);


volatile int32 sizeTargetRaw = 1 << 24;
volatile int32 sizeTickRaw = 16777;


int main() {
	int32 result = SizeRunRaw(sizeTargetRaw, sizeTickRaw);
	return result > 1000 ? 1 : 0;
}
