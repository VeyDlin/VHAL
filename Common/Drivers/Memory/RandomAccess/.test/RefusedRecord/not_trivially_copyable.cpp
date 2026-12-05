// expect: RandomAccess::Record copies the bytes of DataType to the bus, so DataType must be trivially copyable
#include <Drivers/Memory/RandomAccess/Record.h>

// The record writes the bytes of DataType to the bus as they are, so a type with a user copy constructor is refused.
struct Tagged {
	Tagged(const Tagged &);
	int value;
};

RandomAccess::Record<Tagged> record;
