// The baseline of the Cortex-M0+ motion size probes: a SizeRunRaw with no block, so that the table gives the cost of the block alone.
#include <Utilities/DataTypes.h>


int32 SizeRunRaw(int32 targetRaw, int32 dtRaw) {
	return targetRaw + dtRaw;
}
