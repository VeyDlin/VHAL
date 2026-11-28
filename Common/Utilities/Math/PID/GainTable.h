#pragma once
#include <cstddef>


namespace PID {


// A gain schedule: the gains of a row apply at its schedule value x. Between two rows the gains are interpolated linearly, and outside
// the table they are the gains of the nearest row. The rows rise in x (the builder checks it).
template<typename Type, std::size_t Rows>
struct Table {
	struct Row {
		Type x = Type(0);
		Type proportional = Type(0);
		Type integral = Type(0);
		Type derivative = Type(0);
	};


	Row rows[Rows];
};


}
