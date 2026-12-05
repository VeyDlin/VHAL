#include <Utilities/Data/RegisterMap/RegisterDescriptor.h>
#include <Utilities/Data/RegisterMap/RegisterImage.h>


// The size probe of the image: a driver that uses only Get and Set. It must link no bus code and no RegisterInfo table; the check
// searches the object for the table and the image's static arrays.
constexpr auto Value = RegisterDescriptor<uint8>(0x68, 0x01).ReadWrite();
using Image = RegisterImage<Value>;


int UseImage(Image& image) {
	image.Set<Value>(0x5A);
	return image.Get<Value>();
}
