// expect: use of deleted function
#include <Protocols/Vub/Link/I2cMasterBus.h>


struct SnippetPort {
	enum class Error : uint8 { None };
};


// The hold is a guard, not a bool: without a name it ends at the end of the condition, and the conversion of a temporary is deleted.
void SnippetHold(Vub::I2cMasterBus<SnippetPort>& bus) {
	if (bus.Hold(20U)) {
	}
}
