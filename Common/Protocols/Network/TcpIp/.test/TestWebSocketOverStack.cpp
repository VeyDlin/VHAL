// The WebSocket client and the WebSocket route over two of our stacks on a clean simulated wire: the upgrade, text and a 10 KB binary message both
// ways, a ping, and the close from each side. The suite is WebSocketOverStackSuite.h, the same as the run with loss.
#include "WebSocketOverStackSuite.h"


int main() {
	return RunSuite(false);
}
