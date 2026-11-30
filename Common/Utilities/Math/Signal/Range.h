#pragma once


// A closed interval of values with a minimum and a maximum. A block with output or integrator limits holds one of these, and the block's
// own setters check that the minimum is not above the maximum before they store it.
namespace Signal {


template<typename Type>
struct Range {
	Type minimum = Type(0);
	Type maximum = Type(0);
};


}
