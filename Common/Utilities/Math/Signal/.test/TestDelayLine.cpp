#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/Signal/DelayLine.h>
#include <Utilities/Math/Simulation/Thermal/DelayLine.h>
#include <VhalCheck.h>
#include <type_traits>


// Host tests of the transport delay: the values come back after the depth of pushes, zero before, on float, double and IQ. The
// Simulation::DelayLine is an alias of the same type.


static_assert(std::is_same_v<Simulation::DelayLine<double, 8>, Signal::DelayLine<double, 8>>);


namespace {


template<RealType T>
void CheckDelay() {
	Signal::DelayLine<T, 4> line;
	VHAL_CHECK(line.Delayed(1) == T(0));
	VHAL_CHECK(line.Delayed(4) == T(0));

	line.Push(T(1));
	line.Push(T(2));
	line.Push(T(3));
	VHAL_CHECK(line.Delayed(1) == T(3));
	VHAL_CHECK(line.Delayed(2) == T(2));
	VHAL_CHECK(line.Delayed(3) == T(1));
	VHAL_CHECK(line.Delayed(4) == T(0));

	// The buffer wraps: after four more pushes the first value is gone.
	line.Push(T(4));
	line.Push(T(5));
	VHAL_CHECK(line.Delayed(1) == T(5));
	VHAL_CHECK(line.Delayed(4) == T(2));
}


// A depth outside 1 to Capacity is refused with zero, on a Capacity that is not a power of two: no wrap reads another slot.
template<RealType T>
void CheckRefusedDepth() {
	Signal::DelayLine<T, 3> line;
	line.Push(T(1));
	line.Push(T(2));
	line.Push(T(3));
	line.Push(T(4));
	VHAL_CHECK(line.Delayed(1) == T(4));
	VHAL_CHECK(line.Delayed(3) == T(2));
	VHAL_CHECK(line.Delayed(0) == T(0));
	VHAL_CHECK(line.Delayed(4) == T(0));
	VHAL_CHECK(line.Delayed(5) == T(0));
}


}


int main() {
	CheckDelay<float>();
	CheckDelay<double>();
	CheckDelay<iq24>();
	CheckRefusedDepth<float>();
	CheckRefusedDepth<double>();
	CheckRefusedDepth<iq24>();

	return VhalCheck::Finish("TestDelayLine");
}
