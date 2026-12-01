// expect: DitherOscillator: the period must be at least 4 ticks
#include <Utilities/Math/Tuning/Extremum/Dither.h>


// A dither of three ticks per cycle is not sampled finely enough for its sine, so the oscillator is refused.
Tuning::DitherOscillator<float, 3> oscillator;
