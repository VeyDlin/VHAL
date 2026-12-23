# CommandStatusText

`Common/Utilities/CommandLine/CommandStatusText.h`: the name of each `ResultStatus`, for the standard handler's `CommandFailed` text.

```cpp
inline constexpr std::array<std::string_view, static_cast<std::size_t>(ResultStatus::connectionReset) + 1> CommandStatusNames = {{ "ok", "error", ... }};
```

The array is indexed by the status value, so it has one name for each status from `ok` to `connectionReset`: 166 entries, in order of `Utilities/Result/ResultStatus.h`. A failed command prints `<command>: <name>`, for example `key: invalidParameter`.

The table is `inline constexpr`, and only `CommandMessages.h` refers to it. A console whose set has its own `Default()` never calls that code, so the table is not linked, as the link check showed: a host build with a `Default()` set and no `Help` had no status name and no `unknown command` text.

The array is sized from `lastResultStatus`, the constant after the enum in `ResultStatus.h`, which names the last enumerator. A status added to `ResultStatus` must move that constant and add its name in the same change; otherwise the new status has no name in the table.

`CommandStatusName(status)` returns the name, or `unknown` when the value is above the table, for a status cast from a number outside the enumeration.
