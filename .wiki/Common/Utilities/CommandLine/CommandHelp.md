# CommandHelp

`Common/Utilities/CommandLine/CommandHelp.h`: the `Help` module. It answers `help`, `help <path>`, `<path> -h` and a group path alone from the set's declarations. Listed after the application type: `CommandLine<Set, App, Help>`. A trailing `-h` is a request after `help` too: `help motor -h` answers as `motor -h`, and `help -h` lists the top level.

For the output, the rules and the limits, see README.md, Help.

---

## Structure

| Part | Use |
|---|---|
| `HelpModule<LineSize>` | The module. Hooks `OnCharacter`, `OnEvent` and `OnLineEnd` (returns true for a help request). Has no `Provides` or `Needs`. `KeepsLineCopy` is true, so the order check finds it. Its line copy holds `LineSize` characters |
| `Help` | `HelpModule<64>`: the default, enough for the help lines of most sets |
| `CommandHelpWord(text, position)` | The next word of a text, or an empty view |
| `CommandHelpPad(out, n)` | `n` spaces |
| `CommandHelpPathLength<Set>()` | The longest path to a command, with the space before each word, at compile time |
| `CommandHelpLineLength<Set>()` | The longest help line: `help`, the longest path, and ` -h`, at compile time |
| `CommandHelpDescribe(out, declaration)` | An argument's kind, range or values, and default. A float writes its range and default with two decimals. A secret writes `secret text of at most N characters, shown as *`, with no default |
| `CommandHelpUsage(out, declaration)` | `<name>` or `[name]` |
| `CommandHelpCommandPage` | The item visitor: writes one command, from its typed `CommandItem` |
| `CommandHelpCommandVisit` | The level visitor for a command, through `VisitCommand` |
| `CommandHelpLevelPage` | The level visitor: writes a group's header and its entries |
| `CommandHelpLookup` | The level visitor: finds a word by `TreeStep` and `TreePayload` |

The visitors are the set's typed view: `VisitLevel` gives the typed level at a group path, and `VisitCommand` gives the typed item of a command. A command's arguments are read with `CommandPackForEach`, so the output uses each declaration's real type. The `uint64` limits are printed in full, not clamped.

`CommandHelpPathLength` walks the set's builder items at compile time. A group item adds its name and the path under it; a command item adds its name. Every group has commands, so a path through a group is longer than the group name alone, and the maximum covers the paths that end at a group too.

---

## Hooks

- `OnCharacter` copies the characters as the console reads them. A tab is a space. Backspace and DEL remove the last one. Other bytes outside `0x20`–`0x7E` are not copied, as the console ignores them. It returns false, so the console still reads the character.
- `OnEvent` clears the copy for `Interrupt`, `TerminalOpened` and `TerminalClosed`, and marks it lost for `InputOverflow`. It returns false.
- `OnLineEnd` answers the line when it is not lost, then clears the copy. The line is the `LineEditing` buffer when that is listed (`WithModule<CommandLineBufferFeature>`), with no length limit. Otherwise it is the copy, and a copy that overflowed (`tooLong`) goes to `RefuseLongHelp`. It returns true when it answered. Its `static_assert` requires a set with commands or groups, and, without a line buffer, a copy that holds `CommandHelpLineLength<Set>()`.
- `tooLong` marks a copy that overflowed, which is kept apart from `lost` (`InputOverflow`), so a long line with `LineEditing` is still answered.
- `RefuseLongHelp` takes a line that overflowed the copy only when its first word is `help` and the set has no command named `help`: every such line is a help request. It raises `InputOverflow`, so the console answers with the standard text (`input lost`), or with the set's `Default()`, and the line is not read as an unknown command. Any other long line is left to the parser, as it was before.

---

## Answer

`Answer<Commands>(out)` splits the copy into words, and counts them and keeps the last one.

- The first word is `help`, and no command of the top level is named `help`: the path is the words after the first.
- Otherwise, when the last word is `-h` and there are at least two words: the path is the words before the last one.
- Otherwise the line is a request only when every word names a group at its level. That group path is listed as `help <path>` lists it. Any other line is not a request, and it runs as a command.

It then walks the path. Each word is looked up at the current level with `VisitLevel`, from `groups` and `depth`. For a `help` or `-h` request, a word that names nothing prints `unknown command '<word>', try help`. For a group path alone, a word that names nothing, or a command, leaves the line to run: the parser then raises its own event. A group pushes its index on `groups` and its name on `names`. A command ends the walk of a request.

Then it prints the command at its level with `VisitCommand`, or the level with `CommandHelpLevelPage` (the header only when the path ends at a group).

`groups` and `names` have `Commands::GroupDepth + 1` entries, so a set with no groups still has one.

---

## Limits

- `Help` is `HelpModule<64>`. A set whose longest help line is longer needs a listed `HelpModule<LineSize>` with a large enough `LineSize`; the default Help refuses such a set at compile time instead of answering wrongly.
- `CommandHelpLineLength<Set>()` is derived from the declarations: `7` (for `help` and ` -h`) plus the longest path of names. Command and group names have no fixed maximum, so the copy is checked per set.
- A line longer than the copy is refused as `InputOverflow` when it starts with `help` and the set has no command named `help`. Other long lines run as usual.
- The copy and its state are the object's: `LineSize` bytes and a length, in the console object when `Help` is listed.
- The module is not thread safe. It is used from `Process` only, as all the module hooks are.
- A module listed before `Help` that takes a character, a key or an event hides it, so the copy can differ from the console's line. That is a compile error, except for the modules on the line buffer (`LineEditing`, `History`), which Help does not need the copy for.
