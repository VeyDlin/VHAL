// expect: KeyValueStore: MaxPayload is outside 1 to 65535 bytes
#include <Utilities/Database/KeyValueStore/KeyValueStore.h>


// A store with no payload byte is refused when the class is instantiated.
KeyValueStore<0> store;
