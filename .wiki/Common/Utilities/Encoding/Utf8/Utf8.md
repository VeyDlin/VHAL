# Utf8

UTF-8 validation as RFC 3629 defines it: one to four bytes per character, code points U+0000 to U+10FFFF, no overlong forms and no encoded surrogates. It is used by the WebSocket and MQTT code. It keeps no buffer and allocates nothing.

Header: `Common/Utilities/Encoding/Utf8/Utf8.h`, class `Utf8`.

## Table of Contents

- [Quick Start](#quick-start)
- [API Reference](#api-reference)
  - [IsValid](#isvalid)
  - [Validator](#validator)
- [Constant Expressions](#constant-expressions)
- [Tests](#tests)

## Quick Start

```cpp
#include <Utilities/Encoding/Utf8/Utf8.h>

bool ok = Utf8::IsValid("h\xC3\xA9llo"); // true
bool bad = Utf8::IsValid("\xED\xA0\x80"); // false: an encoded surrogate
```

## API Reference

### IsValid

```cpp
static constexpr bool IsValid(std::string_view text);
```

True when `text` is well-formed UTF-8 from its first byte to its last. An empty text is valid.

### Validator

```cpp
struct Validator {
    constexpr bool Feed(uint8 byte);
    constexpr bool Complete() const;
};
```

The incremental check, for text that arrives in pieces. `Feed` takes the next byte and returns `false` at the first byte that cannot continue a valid text; after a `false` the result is not meaningful. `Complete` is `true` when no character is left open, so a text is valid when every byte was fed, no `Feed` returned `false` and `Complete` is `true`. A `Validator` keeps its state between calls, so it can span fragments of a message and socket reads.

```cpp
Utf8::Validator validator;
bool accepted = validator.Feed(0xE2) && validator.Feed(0x82) && validator.Feed(0xAC);
bool whole = accepted && validator.Complete(); // true: U+20AC
```

## Constant Expressions

`IsValid`, `Validator::Feed` and `Validator::Complete` are `constexpr`, so a literal can be checked at compile time:

```cpp
static_assert(Utf8::IsValid("h\xC3\xA9"));
```

## Tests

`Common/Utilities/Encoding/Utf8/.test/TestUtf8.cpp` checks each byte range of RFC 3629 at its ends, overlong forms, encoded surrogates, code points above U+10FFFF, truncated sequences, the `Validator` fed byte by byte, and the compile-time uses.
