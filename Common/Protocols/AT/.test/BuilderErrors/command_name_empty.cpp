// expect: a command name is empty
#include <Protocols/AT/AtCommandSet.h>

using Set = AtCommandSet<+[] {
	return AtCommandSetBuilder()
		.Command<"">().Run();
}>;

static_assert(Set::CommandCount == 1);
