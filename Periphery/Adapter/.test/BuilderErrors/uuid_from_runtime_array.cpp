// expect: is not a constant expression
#include <Adapter/BleAdapter.h>


BleAdapter::Uuid Make(const char (&text)[5]) {
	return BleAdapter::Uuid(text);
}
