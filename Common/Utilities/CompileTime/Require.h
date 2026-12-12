#pragma once
#include <Utilities/CompileTime/TextLiteral.h>
#include <cstddef>


// The compile-time checks of the library. A check is a constexpr function that, when its condition does not hold, calls
// CompileTimeError<Message>() or CompileTimeErrorValue<Message, Value>() inside an `if consteval` branch. The two error functions
// are declared and never defined, and the diagnostic prints the message, which is carried by the template argument.
//
// What happens now:
// - A constant expression that fails a check does not compile, and the compiler prints the message.
// - A builder evaluated at run time runs no checks. Its `if consteval` branch is empty at run time, so it references nothing
//   and links.
// - The library evaluates builders only in constant expressions. A builder that is evaluated at run time is not checked.
//
// Why the calls sit in `if consteval`: a named builder's body is emitted as a function, even at -O0. Without the branch, the
// run-time body would reference the undefined error functions, and the link would fail. With the branch, the body references
// nothing at run time.
//
// Every message starts with the name of the module that checks it, followed by a colon and a space, as in "AT: name is too long".


// Declared, never defined. Called only in a constant expression, from the `if consteval` branch of Require.
template<TextLiteral Message>
void CompileTimeError();


// Checks the condition in a constant expression. When it does not hold, the error is a compile-time error with Message. At run
// time, the function runs no check.
template<TextLiteral Message>
constexpr void Require(bool condition) {
	if consteval {
		if (!condition) {
			CompileTimeError<Message>();
		}
	}
}


// Declared, never defined. Value is a template argument of the diagnostic, so the message can show the value that failed.
// Called only in a constant expression, from the `if consteval` branch of RequireValue.
template<TextLiteral Message, std::size_t Value>
void CompileTimeErrorValue();


// Checks the condition in a constant expression. When it does not hold, the error is a compile-time error with Message and Value.
// At run time, the function runs no check.
template<TextLiteral Message, std::size_t Value>
constexpr void RequireValue(bool condition) {
	if consteval {
		if (!condition) {
			CompileTimeErrorValue<Message, Value>();
		}
	}
}
