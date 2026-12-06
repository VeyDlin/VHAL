#pragma once
// The neutral vocabulary of the shared GPIO EXTI scenarios and of their host model. It names no vendor symbol. Each family's
// shim maps the LL names of its own headers to these values, so a shim defines only names that its family's headers have.
// A port is the value that an EXTI line stores for its port, and a line is an index of the EXTI model, from 0 to 15.
#include <VHAL.h>


namespace GpioExtiVocabulary {


enum class Port : uint32 { A, B, C, D, E, F, G, H, I, J, K };


}
