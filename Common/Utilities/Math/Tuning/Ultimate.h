#pragma once
#include <concepts>


namespace Tuning {


// The ultimate point of a loop that a relay makes oscillate: the ultimate gain Ku, the ultimate period Pu in seconds (the period of the
// averaged cycles over the tick rate), and the quality of the oscillation, which is the largest relative spread of the periods and of
// the amplitudes of the averaged cycles. A quality of zero is a steady oscillation. The rules of Rule.h take gain and period in seconds,
// the units the PID controller uses for its integral and derivative gains.
template<std::floating_point RealType>
struct Ultimate {
	RealType gain = RealType(0);
	RealType period = RealType(0);
	RealType quality = RealType(0);
};


}
