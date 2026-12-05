// expect: a command name has a space
#include <Protocols/AT/AtCommandSet.h>

using Set = AtCommandSet<+[] {
	return AtCommandSetBuilder()
		.Command<"+WIFI JOIN">().Run();
}>;

static_assert(Set::CommandCount == 1);
