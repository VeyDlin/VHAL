#include <VHAL.h>
#include <VhalCheck.h>
#include <Utilities/Data/ByteConverter.h>


// ByteConverter's users see its byte helpers, not the register map's names. ValueInfo and RegisterMapShape are declared here at global
// scope, as a user of ByteConverter would declare them; the header that includes ByteConverter must not define them.


struct ValueInfo {
	int field;
};


template<typename Item>
struct RegisterMapShape {
	Item item;
};


void UserNamesStayFree() {
	ValueInfo info{ 7 };
	RegisterMapShape<int> shape{ 3 };
	VHAL_CHECK_EQ(info.field, 7);
	VHAL_CHECK_EQ(shape.item, 3);
}


int main() {
	UserNamesStayFree();

	return VhalCheck::Finish("TestByteConverterNames");
}
