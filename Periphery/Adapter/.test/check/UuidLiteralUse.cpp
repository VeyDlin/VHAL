#include <Adapter/BleAdapter.h>


// The literal forms of a BLE UUID as a program uses them. The object of this unit must not hold the text of the UUID, because a
// literal is read while the program compiles (see UuidLiteralObject.cmake).
BleAdapter::CharacteristicStatic<2> timer { "6E400002-B5A3-F393-E0A9-EB0E24DCCA9E", { .read = true, .notify = true } };
BleAdapter::CharacteristicStatic<2> level { 0x2A19, { .read = true } };


BleAdapter::Characteristic *Table(int index) {
	return index == 0 ? &timer : &level;
}
