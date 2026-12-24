// The HTTP client and server over two of our stacks on a clean simulated wire: a GET, a POST of 20 KB, a chunked answer, keep-alive, two clients
// at once, and a client that closes in the middle of its body. The suite is HttpOverStackSuite.h, the same as the run with loss.
#include "HttpOverStackSuite.h"


int main() {
	return RunSuite(false);
}
