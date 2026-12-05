# RegisterFailure

Header: `#include <Utilities/Data/RegisterMap/RegisterFailure.h>`

The result of a register sequence: the index of the failed step, the pair inside a write list, and the status. The script and the
chain return it, and the image returns it from `Load`, `Store` and `Verify`.

```cpp
struct RegisterFailure {
	uint16 index;
	uint8 pair;
	ResultStatus status;
};
```

| Field | Meaning |
|---|---|
| `index` | the row or call index of the failure, or the register's declaration index for an image operation |
| `pair` | the index of the failing pair inside a `WriteList`; 0 for every other step and for a pass |
| `status` | `ok` for a pass, otherwise the bus status or the step's own refusal (`writeError`, `notRecognized`, `timeout`, `invalidParameter`) |

A pass has `status == ResultStatus::ok`, `pair == 0`, and an `index` equal to the step or register count. The header reaches no bus
header, so a driver that uses only the image includes no bus code for the failure type.
