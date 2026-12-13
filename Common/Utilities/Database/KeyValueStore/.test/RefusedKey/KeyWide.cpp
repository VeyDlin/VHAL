// expect: KeyValueStore: Key must be uint8, uint16 or uint32
#include <Utilities/Database/KeyValueStore/KeyValueStore.h>


// A key wider than 32 bits is refused when the class is instantiated.
KeyValueStore<1, uint64> store;
