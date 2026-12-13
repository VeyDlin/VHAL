// expect: MQTT: AssignedIdentifierLength() needs a length from 1 to 65535 bytes, the longest UTF-8 string of the protocol
#include <Protocols/Network/Mqtt/ClientBuilder.h>


// A buffer of 0 bytes cannot hold the Assigned Client Identifier, so the builder refuses it.
static_assert(Mqtt::ClientBuilder().Version5().AssignedIdentifierLength(0U).GetSettings().assignedIdentifierLength == 1U);
