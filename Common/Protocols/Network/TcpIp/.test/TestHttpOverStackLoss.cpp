// The HTTP suite of TestHttpOverStack.cpp, with 1 % of the frames lost in each direction (FaultLink, OverStackWire.h). The exchanges are the same, so
// a failure here that the clean run does not show is a loss the stack did not recover from, or a stall that the clean wire does not have.
#include "HttpOverStackSuite.h"


int main() {
	return RunSuite(true);
}
