// expect: Network: an IPv4 octet is not between 0 and 255
#include <Adapter/Utilities/NetworkTypes.h>

constexpr Ipv4Address address(10, -1, 0, 1);
