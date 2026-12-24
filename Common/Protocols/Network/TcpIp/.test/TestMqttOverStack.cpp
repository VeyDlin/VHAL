// The MQTT broker and two clients over two of our stacks on a clean simulated wire: a publish both ways at QoS 0, 1 and 2, a keep-alive window,
// and a disconnect. The suite is MqttOverStackSuite.h, the same as the run with loss.
#include "MqttOverStackSuite.h"


int main() {
	return RunSuite(false);
}
