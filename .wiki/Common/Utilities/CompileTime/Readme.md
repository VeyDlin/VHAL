# CompileTime

The compile-time checks of the library are in `Common/Utilities/CompileTime/`. `Require.h` holds the checks, and `TextLiteral.h` holds the string literal type that carries their messages. `TypeList.h` holds the searches over a list of types, described on the [TypeList](TypeList.md) page.

| Function | Checks | Diagnostic |
|---|---|---|
| `Require<"Module: message">(condition)` | a condition | the message |
| `RequireValue<"Module: message", value>(condition)` | a condition, with a value to show | the message and the value |

A check is a `constexpr void` function. When its condition is false, and it is evaluated in a constant expression, it calls a function that is declared and never defined. Such a constant expression does not compile, and the compiler prints the message, which is a template argument.

At run time a check does nothing. The call sits in an `if consteval` branch, so a check that runs at run time references no error function and links at any optimisation level. The library evaluates builders only in constant expressions, so a named builder, a `static constexpr` lambda that is not inline in a template argument, is checked where it is used as a constant and links at -O0 as well as at -O1 and above. A check that is not evaluated at compile time is not checked.

```cpp
#include <Utilities/CompileTime/Require.h>

constexpr int CheckedSum(int first, int second) {
	Require<"CompileTime: the sum is not negative">(first + second >= 0);
	return first + second;
}

constexpr int result = CheckedSum(-4, 1);
```

`RequireValue` takes the value as a second template argument, of type `std::size_t`. Use it when the message needs the value that failed:

```cpp
constexpr int CheckedValue(int value) {
	RequireValue<"CompileTime: the first value is below 10", 10>(value < 10);
	return value;
}
```

## Messages

Every message starts with the name of the module that checks it, then a colon and a space, then the message:

```text
AT: a command name is empty
Modbus: timeout must be above 0 ms
```

The module name opens the message, so the text names the library that reports the failure. A `RequireValue` message does not write the value into its text: the value is a separate template argument, and the diagnostic prints it.

`TextLiteral<Size>` is the type of a message. It is a class with a `char` array and a constructor from a string literal of the same size. `GetLength()` gives the length without the terminating NUL, and `View()` gives a `std::string_view` of the text.

## The GCC diagnostic

The failing snippet below is `Common/Utilities/CompileTime/.test/BuilderErrors/require_fails.cpp`, compiled with g++ 15.2 and `-std=c++23`:

```cpp
constexpr int CheckedSum(int first, int second) {
	Require<"CompileTime: the sum is not negative">(first + second >= 0);
	return first + second;
}

constexpr int result = CheckedSum(-4, 1);
```

GCC prints the call chain and then the error. The error line that carries the message is:

```text
Common/Utilities/CompileTime/Require.h:34:50: error: call to non-'constexpr' function 'void CompileTimeError() [with TextLiteral<...auto...> Message = TextLiteral<37>{"CompileTime: the sum is not negative"}]'
```

The `in 'constexpr' expansion of 'Require<...>'` line above it names the check that failed. For `RequireValue` the error line carries the value after the message, as `Value = 10` in the template arguments:

```text
Common/Utilities/CompileTime/Require.h:52:62: error: call to non-'constexpr' function 'void CompileTimeErrorValue() [with TextLiteral<...auto...> Message = TextLiteral<41>{"CompileTime: the first value is below 10"}; long long unsigned int Value = 10]'
```

## Run time

A check that runs at run time does nothing: its condition is not tested, and no message is printed. Before #167 such a check failed at link time, or aborted on the host. Now a builder that is evaluated only at run time runs no checks, and the library does not evaluate builders at run time. No host definitions of the error functions are needed.

## Builder arguments

A builder takes a function that returns the builder, written as the lambda itself: `CommandSet<[] { return ...; }>`. A `+` in front of the lambda, which turns it into a function pointer, is accepted too. Inside a `.cpp` file, or inside a class or a function, write the lambda in place. In a header at namespace scope that several files include, the lambda gives each file its own type: a class with external linkage that holds it then has a field of internal linkage, and g++ warns with `-Wsubobject-linkage` (the `+` form does not cure this: it warns in fewer cases, and the type differs between the files all the same). There, name the function instead: `inline constexpr` function, as in `using Routes = HttpRouteSet<&BuildRoutes>;`, or an inline variable that holds the lambda, as in `inline constexpr auto buildRoutes = [] { ... };` with `HttpRouteSet<buildRoutes>`. Both give one type in every file, and the two compilers print no warning for either.

The forms give the same behaviour and the same RAM, but the code size may differ a little. With the bare lambda, or with an `inline` function, GCC treats the member functions of the class as visible to other files. With the `+` form in a `.cpp` file, it knows that they are used only there. So it decides differently what to inline, and the result goes both ways. Measured on whole demo images, bare against `+`: from 348 bytes less (Modbus server, Cortex-M4, `-Os`) to 816 bytes more (VUB stack with file transfers, ESP32-P4, `-O2`), and no difference in most of them. Where the last bytes count, build both forms.

## Module prefixes

The prefixes in use in the tree, from the `Require<"...">` and `RequireValue<"...">` calls:

| Prefix | Module |
|---|---|
| `AT` | `Protocols/AT` |
| `CRC` | `Utilities/Checksum/Crc` |
| `CommandLine` | `Utilities/CommandLine` |
| `Fat12` | `Utilities/FileSystem` |
| `Modbus` | `Protocols/Modbus` |
| `Regex` | `Utilities/Regex` |
| `RegisterBus` | `Drivers/Bus/RegisterBus` |
| `RegisterMap` | `Utilities/Data/RegisterMap` |
| `RTU` | `Protocols/Modbus/Rtu` |
| `USB` | `Protocols/Usb` |
| `VUB` | `Protocols/Vub` |

The host tests of this module use the prefix `CompileTime`. A module that adds a check takes its own prefix, in the same form.
