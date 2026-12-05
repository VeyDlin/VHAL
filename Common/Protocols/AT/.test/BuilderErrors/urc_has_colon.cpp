// expect: a URC prefix has a colon or a comma
#include <Protocols/AT/AtCommandSet.h>

using Set = AtCommandSet<+[] {
	return AtCommandSetBuilder()
		.Urc<"+IPD:">();
}>;

static_assert(Set::UrcCount == 1);
