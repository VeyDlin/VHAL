// expect: FlashLog: WriteGroup needs FlashLog<MaxPayload, true>
#include <Drivers/Memory/FlashLog/FlashLog.h>


// A log with groups off has no WriteGroup, so the call is refused when it is compiled.
void WriteTwo(FlashLog<8>& log) {
	FlashLog<8>::GroupItem item;
	auto source = [&item](uint32 index) -> FlashLog<8>::GroupItem {
		(void)index;
		return item;
	};

	log.WriteGroup(1, source);
}
