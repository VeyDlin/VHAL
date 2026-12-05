// expect: a reply prefix is empty
#include <Protocols/AT/AtCommandSet.h>

using Set = AtCommandSet<+[] {
	return AtCommandSetBuilder()
		.Command<"+CIFSR">().Run().Reply("");
}>;

static_assert(Set::CommandCount == 1);
