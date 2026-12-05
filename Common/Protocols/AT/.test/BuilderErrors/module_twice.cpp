// expect: a module is given twice
#include <Protocols/AT/AtCommandSet.h>
#include <Protocols/AT/Modules/AtDataMode.h>

using Set = AtCommandSet<+[] {
	return AtCommandSetBuilder()
		.Modules(AtDataMode)
		.Modules(AtDataMode);
}>;

static_assert(Set::CommandCount == 0);
