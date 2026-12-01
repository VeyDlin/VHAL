#pragma once


// A closed interval of values with a minimum and a maximum. A block with output or integrator limits holds one of these. The
// minimum is stored as given: nothing checks that it is not above the maximum.
namespace Signal {


template<typename Type>
struct Range {
	Type minimum = Type(0);
	Type maximum = Type(0);
};


}
