// expect: RegisterImage: a read-only register cannot be set
#include <Utilities/Data/RegisterMap/RegisterDescriptor.h>
#include <Utilities/Data/RegisterMap/RegisterImage.h>


// A set on a read-only register is refused when the constant is evaluated.
constexpr auto Status = RegisterDescriptor<uint8>(0x68, 0x1E).ReadOnly();
using Image = RegisterImage<Status>;


constexpr ResultStatus TestSet() {
	Image image{};
	return image.Set<Status>(0x01);
}

constexpr ResultStatus result = TestSet();
