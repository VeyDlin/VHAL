#pragma once
#include <type_traits>


// A builder function: a callable that takes no arguments and returns a value, which the builder reads at compile time. A builder takes
// one as its template argument, and the argument is a lambda or a function, with or without the unary plus:
//
//     using Set = CommandSet<[] {
//         return CommandChain{};
//     }>;
//
// A call with arguments, a function that returns nothing, or a value that is not callable is refused with "constraints not satisfied",
// and the note names BuilderFunction. The check does not evaluate the call, so an error inside the builder keeps its own text.
template<auto Make>
concept BuilderFunction = requires {
	Make();
} && !std::is_void_v<decltype(Make())>;


// A builder function that returns exactly Builder, for a builder whose chain has one type that its class names.
template<auto Make, typename Builder>
concept BuilderFunctionOf = BuilderFunction<Make> && std::is_same_v<decltype(Make()), Builder>;
