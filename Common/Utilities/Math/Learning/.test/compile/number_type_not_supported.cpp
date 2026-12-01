// expect: Learning: the number type is float, double or IQ
#include <Utilities/Math/Learning/RadialBasisNetwork.h>

// An integer has no range and no step, so the builder is refused for the type itself.
Learning::RadialBasisBuilder<int> bad;
