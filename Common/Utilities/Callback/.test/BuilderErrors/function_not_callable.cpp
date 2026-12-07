// expect: Callback::Function
#include <Utilities/Callback/Function.h>

void Build() {
	Callback::Function<int(int)> fromInt = 5;
	(void)fromInt;
}
