# Buffer

Ring buffers and packet queues for embedded systems, built on the VHAL framework. Their elements are kept in a storage that the template parameter selects: an array inside the object, a pinned block of a heap, or memory the caller gives. Their access is chosen by a template parameter too: a critical section for each call, one producer and one consumer without a section, a caller that serializes the calls itself, or one producer whose window overwrites its oldest element.

---

## Table of Contents

- [Quick Start](#quick-start)
- [RingBuffer](#ringbuffer)
  - [Basic Push / Pop](#basic-push--pop)
  - [Peek and Indexed Access](#peek-and-indexed-access)
  - [Transactional Reads](#transactional-reads)
  - [Storage](#storage)
  - [Run-Time Capacity](#run-time-capacity)
  - [Writing Ahead](#writing-ahead)
  - [Access Modes](#access-modes)
  - [Overwrite Mode](#overwrite-mode)
  - [Ordering of a singleWriter Ring](#ordering-of-a-singlewriter-ring)
  - [Members by Mode](#members-by-mode)
  - [Pointer Lifetime](#pointer-lifetime)
  - [Cost of the Modes](#cost-of-the-modes)
  - [RingBuffer API Reference](#ringbuffer-api-reference)
- [PacketQueue](#packetqueue)
- [VariableRecordQueue](#variablerecordqueue)
- [Thread Safety](#thread-safety)

---

## Quick Start

```cpp
#include <Utilities/Buffer/RingBuffer.h>

// A ring buffer holding up to 64 uint8 elements
RingBuffer<uint8, 64> rx;

rx.Push(0xAA);
rx.Push(0xBB);

auto result = rx.Pop();
if (result.IsOk()) {
    uint8 byte = result.Value(); // 0xAA
}
```

`Push` returns a `ResultStatus`, and `Clear` returns nothing. `Pop` and `Peek` return a `Result<T>`: check `IsOk()`, read the element with `Value()`, and read the failure reason with `Error()` when `IsErr()` is true. `Front` and `Peek(index)` return a pointer, which is `nullptr` when no element is held.

---

## RingBuffer

```cpp
template<typename ElementType, uint32 BufferSize, typename Policy = Memory::Inside, RingAccess Access = RingAccess::locked, RingMarks Marks = RingMarks::none>
class RingBuffer;
```

A fixed-capacity circular (ring) buffer of `BufferSize` elements. In every mode but `singleWriterOverwrite`, when full, `Push` returns `ResultStatus::filled` rather than overwriting old data. With `Marks = RingMarks::transactional` the ring supports transactional reads via `MarkRead` / `CommitReads` / `RollbackReads`, which let you peek at data and only remove it once processing succeeds. A ring with `RingMarks::none`, the default, has none of these members.

`Policy` is the storage policy of the ring (see [Storage](#storage)). It defaults to `Memory::Inside`, so `RingBuffer<T, N>` keeps the elements in the object. `Access` is the access mode (see [Access Modes](#access-modes)). It defaults to `RingAccess::locked`.

### Basic Push / Pop

```cpp
RingBuffer<uint16, 128> buf;

buf.Push(1000);
buf.Push(2000);
buf.Push(3000);

buf.Size();      // 3
buf.MaxSize();   // 128
buf.GetFreeSpace(); // 125

auto val = buf.Pop();  // val.Value() == 1000, val.IsOk() == true
auto val2 = buf.Pop(); // val2.Value() == 2000

buf.Clear(); // empties the buffer
```

Push also accepts a pointer:

```cpp
uint16 value = 42;
buf.Push(&value);
```

Bulk calls copy up to the free space (`Push(std::span<const ElementType>)`) or up to the size of the output span (`Pop(std::span<ElementType>)`) and return the count copied. In locked mode the whole copy runs in one critical section.

`TryPush(element)` and `TryPop(element)` are the per-element forms for a hot path: they return a `bool` instead of a `Result`, and `TryPop` takes the element into a reference. `TryPush` is inline; `TryPop` is an ordinary function. `TryPush` returns false when the ring is full or not ready, and `TryPop` returns false when the ring is empty or marked reads are uncommitted.

```cpp
RingBuffer<uint8, 16> ring;

if (ring.TryPush(0x42)) {
    uint8 byte = 0;
    if (ring.TryPop(byte)) {
        // byte == 0x42
    }
}
```

### Peek and Indexed Access

```cpp
RingBuffer<char, 32> buf;
buf.Push('A');
buf.Push('B');
buf.Push('C');

// Peek at the front element without removing it
auto front = buf.Peek(); // front.Value() == 'A'; front.IsOk() is false when the buffer is empty

// Random access by index (0 = oldest element)
char second = buf[1]; // 'B'

// Peek multiple elements into a local array
char out[2];
uint16 count = buf.PeekMultiple(out, 2);       // out = {'A','B'}, count = 2
uint16 count2 = buf.PeekMultiple(out, 2, 1);   // out = {'B','C'}, offset = 1

// Pointers to the elements, in place: nullptr when the index is not held
const char* oldest = buf.Front();  // *oldest == 'A'
const char* last = buf.Peek(2);    // *last == 'C'
const char* none = buf.Peek(3);    // nullptr
buf.Drop(2);                       // removes 'A' and 'B'; the front is 'C'
```

### Transactional Reads

Transactional reads let you inspect data, then either commit (remove) or rollback (keep) it. This is useful when you need to parse a message from the buffer but want to keep the data if parsing fails.

Marks are an option of the ring, `RingMarks::transactional` (the fifth template argument). A ring with `RingMarks::none`, the default, has no mark count and no check of one: `MarkRead`, `CommitReads`, `RollbackReads` and `GetUncommittedCount` do not exist for it, and its code and RAM carry nothing for them.

```cpp
RingBuffer<uint8, 256, Memory::Inside, RingAccess::locked, RingMarks::transactional> buf;
// ... assume buf has data ...

// Peek at data without removing
uint8 header[4];
buf.PeekMultiple(header, 4);

// Mark elements as "tentatively read"
buf.MarkRead(4);

// If processing succeeds, commit
buf.CommitReads();

// If processing fails, rollback -- data stays in buffer
buf.RollbackReads();

// Check how many reads are pending
uint16 pending = buf.GetUncommittedCount();
```

`Pop` and `Drop` remove nothing while marks are pending, as they refuse to take elements that a transaction has not decided on.

### Storage

The third template argument selects where the elements are kept. Each policy is in `Utilities/Memory/Storage.h`.

| Policy | Elements are | Object holds | Use |
|---|---|---|---|
| `Memory::Inside` (default) | an array of the object | the elements and the indexes | a fixed ring in a static or stack object |
| `Memory::PinnedFromHeap<heap>` | a pinned block of `heap` | a pointer and the indexes | a ring whose size is chosen from a heap; the block is freed with the ring |
| `Memory::External` | memory the caller passes | a pointer, a length and the indexes | a ring over a buffer that a DMA or another module owns |

```cpp
RingBuffer<uint8, 256> fixed;                                            // Memory::Inside

Memory::Heap<> heap(arena, sizeof(arena));                                // a static object
RingBuffer<uint8, 256, Memory::PinnedFromHeap<heap>> pooled;                    // a pinned block of heap

uint8 dmaBuffer[256];
RingBuffer<uint8, 256, Memory::External> given{std::span<uint8>(dmaBuffer)};
```

- `PinnedFromHeap` takes its block when the ring is constructed and releases it when the ring is destroyed. The heap must be a static object, and it must be constructed before the ring. A debug build asserts this. A ring that is a static object in another translation unit is built on first use (a function-local static), so the heap exists by then.
- `External` needs a span of at least as many elements as the ring's storage: `BufferSize` in locked, callerLocked and singleWriterOverwrite mode, and `BufferSize + 1` in singleWriter mode, which keeps one slot empty for its indexes. A shorter span leaves the ring not ready.
- A ring that is not ready refuses its writes: `Push` returns `ResultStatus::notReady` and the bulk `Push` returns 0. `Size()` stays 0, and `Pop` and `Peek` return empty.
- The policy changes only where the elements are. The operations and the transactional reads are the same for every policy.

Memory costs of the locked mode, measured on Cortex-M0+ and M4 with a ring of 16 `uint8` elements:

- `Inside` takes 22 bytes in the object (16 elements and 6 bytes of indexes).
- `PinnedFromHeap` takes 12 bytes in the object (a pointer and the indexes). Its block takes the heap's block header (12 bytes on Cortex-M0+) and the elements, with the block size rounded up to 8 bytes. A ring of 16 bytes therefore costs 40 bytes in all, 18 bytes more than `Inside`.
- The flash cost of `PinnedFromHeap` is the heap's allocator, once per program (about 1 KB of text on Cortex-M0+), and about 96 bytes of text for each further ring that uses it (16 bytes for an `Inside` ring of the same type).

### Run-Time Capacity

The capacity of a ring can be given by a span at run time: `BufferSize` is `CapacityFromSpan`, with `Memory::External`, in the `locked` and `callerLocked` modes. The capacity is then the length of the span.

```cpp
std::array<uint8, 100> memory = {};
RingBuffer<uint8, CapacityFromSpan, Memory::External> ring{std::span<uint8>(memory)};
// ring.MaxSize() is 100

std::array<uint8, 200> larger = {};
ring.Rebind(std::span<uint8>(larger)); // ok while the ring holds no elements and no marked reads
// ring.MaxSize() is 200
```

- The ring is ready when its span holds 1 to 65535 elements. A ring that is not ready refuses its writes, holds no elements, and reports `IsEmpty()` true and `IsFull()` false.
- `Rebind` gives the ring a new span. It returns `ResultStatus::busy` while the ring holds elements or marked reads, and `ResultStatus::invalidParameter` for a span above 65535 elements; a refused call leaves the ring as it was. An empty span is allowed and leaves the ring not ready. On `ok` the read index starts at 0.
- The form is refused at compile time with any other policy than `Memory::External`, and in the `singleWriter` and `singleWriterOverwrite` modes.
- Every other member behaves as for a fixed ring of the same capacity. A copy or a move of the ring behaves as for `Memory::External`.

### Writing Ahead

`WriteAhead(offset, elements)` copies `elements` into the free places that start `offset` places past the held elements, and counts none of them. `PublishAhead(count)` then counts up to `count` of the places behind the held elements. A receiver uses it for data that arrives out of order: it writes a segment at its place, and publishes the run of places once the gap before the run is written.

```cpp
RingBuffer<uint8, 8> ring;
const std::array<uint8, 2> later = {0xD0, 0xD1};
const std::array<uint8, 3> earlier = {0xA0, 0xA1, 0xA2};

ring.WriteAhead(3, std::span<const uint8>(later));   // returns 2: the places 3 and 4
ring.WriteAhead(0, std::span<const uint8>(earlier)); // returns 3: the places 0 to 2
ring.PublishAhead(5);                                 // returns 5: the ring holds A0 A1 A2 D0 D1
```

- `WriteAhead` returns 0 when `offset` is at or past the free space, and fewer than `elements.size()` when the free space ends first.
- `PublishAhead` counts at most the free space and returns the count. The places that were not written are undefined, so the caller publishes only the places it wrote, in order from the held end.
- A pop between a write and its publish does not move the written places: a pop moves the oldest element, so the held end stays where it is and the places are counted from there.
- The caller is the only producer from its first `WriteAhead` until its `PublishAhead`, and it does not call `Clear` or `Rebind` in between. A locked ring takes a critical section per call, not across the two, so a `Push` in between moves the held end, and the places written ahead then lie at another offset.
- Offered in the `locked` and `callerLocked` modes, for trivially copyable elements. The form is refused in the `singleWriter` and `singleWriterOverwrite` modes.

### Access Modes

`RingAccess` selects how the ring is shared between contexts:

| Mode | Who calls | Critical section | Barrier | Storage | Fits |
|---|---|---|---|---|---|
| `RingAccess::locked` (default) | any context, any member | one per call, and one for a whole bulk copy | none needed | `BufferSize` elements | several writers, such as a task and an interrupt that both push |
| `RingAccess::singleWriter` | one producer calls `Push`; one consumer calls every other member | none | release store after the data, acquire load of the other index | `BufferSize + 1` elements | an interrupt that produces and a main loop that consumes |
| `RingAccess::singleWriterOverwrite` | one producer calls `Push`; one consumer calls `Newest` | none | release store after the element, acquire load of the write count | `BufferSize` elements | an interrupt that keeps the newest samples and a main loop that reads the window |
| `RingAccess::callerLocked` | the caller makes sure one call runs at a time | none | none | `BufferSize` elements | one thread, or a caller that already holds a section |

A singleWriter ring takes no critical section, so the producer may be an interrupt that runs while the consumer is in the middle of a call. Each index is written by one context only, and the release and acquire orders make the data of an element visible before the index that publishes it. A callerLocked ring keeps the read index and the count that a locked ring keeps, with no critical section and no barrier.

```cpp
// The receive interrupt pushes the byte it received.
RingBuffer<uint8, 256, Memory::Inside, RingAccess::singleWriter> rxBytes;

// Interrupt context
rxBytes.Push(static_cast<uint8>(0x5A));

// Main loop
Result<uint8> byte = rxBytes.Pop();
```

```cpp
// The consumer empties the ring with Drop, since Clear is not offered in singleWriter mode.
RingBuffer<uint8, 8, Memory::Inside, RingAccess::singleWriter> ring;
ring.Push(static_cast<uint8>(1));
ring.Push(static_cast<uint8>(2));
ring.Drop(ring.Size()); // returns 2
```

The mode that fits a case:

- An interrupt produces and the main loop consumes: `singleWriter`.
- An interrupt keeps the newest samples and the main loop reads the window: `singleWriterOverwrite`.
- One thread uses the ring, or a layer that already holds a critical section calls it: `callerLocked`.
- Several contexts push to the same ring: `locked`.

### Overwrite Mode

`RingAccess::singleWriterOverwrite` is a window of the newest `BufferSize` elements. One producer context calls `Push`, which writes at the oldest place of the window: before the ring is full that place has never been written, and afterwards it holds the element that leaves the window. A push never returns `filled`, so the window always advances. One consumer context calls `Newest(index)`, where `0` is the newest element and `BufferSize - 1` is the oldest place of the window.

The mode keeps one 32-bit write count and a mask, so its storage holds exactly `BufferSize` elements. The capacity is a power of two and may pass the 16-bit indexes of the other modes: the count runs over the whole `uint32` range, and the low bits of the count are the slot. A capacity above 65535, such as the 131072 samples of a large FFT, is allowed. `Size`, `IsFull`, `IsEmpty`, `GetFreeSpace`, `Clear`, `Pop`, `Drop`, `Front`, `Peek` and the indexed reads of the oldest element are not offered. `Newest` returns the element by value: the writer can overwrite the slot while the reader reads it, so a pointer or reference would not stay valid.

```cpp
// 256 newest samples from an interrupt, read as a window by the main loop.
RingBuffer<float, 256, Memory::Inside, RingAccess::singleWriterOverwrite> window;

// Interrupt context: after 256 pushes, each push replaces the oldest sample.
window.Push(static_cast<float>(1.0f));
window.Push(static_cast<float>(2.0f));

// Main loop: 0 is the newest sample; the places before the first pushes read zero.
float newest = window.Newest(0);    // 2.0f
float oldest = window.Newest(255);  // 0.0f, nothing has been written there yet
```

A fresh ring reads every unwritten place as zero, so a window that is not full yet is silence followed by the pushed samples. A ring that has been reused or moved into keeps the elements that were left in its storage; construct a fresh ring when the zero fill matters.

The concurrency contract of the mode:

- There is one writer and one reader. `Push` is called by the writer only, and `Newest` by the reader only.
- `Push` stores the element with a relaxed atomic store, then publishes the next write count with a release store. `Newest` loads the count with an acquire load, then the element with a relaxed atomic load. An element is always read whole, never as a mix of two.
- The count is 32 bits and wraps at 2^32. The capacity is a power of two, so the slot after the wrap continues the window.
- The reader loads the count once per `Newest` call, so the window can be mixed while it is written. An element is at most `K` places newer than its place in the window when the read began, where `K` is the number of pushes during the read; it is never older. Neighbours can then repeat or skip across the seam.
- For an exact window, the reader masks the writer's interrupt for the whole read.

An element type of the mode is trivially copyable and at most 32 bits, so one slot access is one bus access. The capacity must be a power of two; a static assertion refuses other sizes. `Memory::External` needs exactly `BufferSize` elements, even above 65535.

### Ordering of a singleWriter Ring

A singleWriter ring and a singleWriterOverwrite ring publish each index after the data it covers, and read the other context's index before they read the data. The port decides the form of these orderings with its declaration of the core count. A port that defines `VHAL_SINGLE_CORE` in its `Platform.h` has one core: the compiler keeps the accesses in order with `std::atomic_signal_fence` and relaxed accesses, and no barrier instruction is emitted. Any other port uses a release store and an acquire load.

| Port | Defines `VHAL_SINGLE_CORE` |
|---|---|
| STM32 | unless `DUAL_CORE` is defined, which the STM32H7 device headers do |
| ENS | always |
| ESP32 | when `CONFIG_FREERTOS_UNICORE` is defined or `SOC_CPU_CORES_NUM` is 1 |
| Host and any other port | never |

The cost of the two forms, measured per operation on a Cortex-M4 (`-Os`) with the method of [Cost of the Modes](#cost-of-the-modes), for a singleWriter `RingBuffer<uint8, 64>`:

| Operation | Single core: text (`dmb`) | Multi core: text (`dmb`) |
|---|---:|---:|
| `Push(value)` | 34 (0) | 42 (2) |
| `TryPop(out)` | 36 (0) | 44 (2) |

The multi-core form adds two barrier instructions of 4 bytes each to each operation: an acquire load of the other index and a release store of its own.

### Members by Mode

| Member | `locked` | `singleWriter` | `singleWriterOverwrite` | `callerLocked` |
|---|---|---|---|---|
| `Push` (all forms, `TryPush` included) | any context | producer only | producer only; the element forms overwrite the oldest element | caller serializes |
| `Pop()`, `Pop(span)`, `TryPop`, `Peek()`, `operator[]`, `PeekMultiple`, `Drop`, `MarkRead`, `CommitReads`, `RollbackReads`, `GetUncommittedCount` | any context | consumer only | not offered | caller serializes |
| `Front()` and `Peek(index)`, returning `const` pointers | any context | consumer only | not offered: `Newest(index)` returns a copy | caller serializes |
| `Newest(index)` | not offered | not offered | consumer only | not offered |
| `Front()` and `Peek(index)`, returning mutable pointers | the caller holds the section | not offered | not offered | caller serializes |
| `Emplace(fill)` | any context | not offered | not offered | caller serializes |
| `Rebind(span)` | run-time form only, while it holds no elements | not offered | not offered | run-time form only, while it holds no elements |
| `WriteAhead(offset, elements)`, `PublishAhead(count)` | producer; the caller makes no `Push`, `Clear` or `Rebind` between the two | not offered | not offered | caller serializes |
| `Size`, `IsFull`, `IsEmpty`, `GetFreeSpace`, `MaxSize` | any context | a snapshot of both indexes | `MaxSize` only: the mode keeps no count, and its capacity may pass 65535 | caller serializes |
| `Clear` | any context | not offered: a compile error that names `Drop` | not offered: a compile error that names the mode | caller serializes |

`Front()` and `Peek(index)` are offered in every mode but `singleWriterOverwrite`. In singleWriter mode they return `const` pointers only. In locked and callerLocked modes they also return mutable pointers, so the element can be changed in the storage. `Drop(count)` removes up to `count` of the oldest elements and returns how many, in every mode but `singleWriterOverwrite`.

`Newest(index)` is offered in the singleWriterOverwrite mode. It returns the element at `index` from the newest (`0` is the newest), copied out of the storage. The index and the capacity are 32-bit values, and the capacity must be a power of two. `Push(span)` is not offered in that mode either: a bulk push would overwrite more of the window than the caller holds.

`Emplace(fill)` is offered in locked and callerLocked modes. It calls `fill` with the free slot and publishes the slot when `fill` returns, so the producer builds the element in place. It returns `filled` when the ring is full, and `fill` is not called then. `fill` runs inside the critical section of a locked ring, so it must not call the ring.

A call of a member that a mode does not offer is a compile error. The error names the reason, such as `RingBuffer::Clear is not offered in singleWriter mode`. The refusals print the compiler's own messages: a mutable `Front()` in singleWriter mode fails with `error: invalid conversion from 'const unsigned char*' to 'uint8*' {aka 'unsigned char*'} [-fpermissive]`, and `Emplace` in singleWriter mode fails with `error: no matching function for call to 'RingBuffer<...>::Emplace(...)'` followed by `note: constraints not satisfied`. In singleWriterOverwrite mode the members that read or remove the oldest element, or report a count, fail with `note: constraints not satisfied`; `Clear` fails with `error: static assertion failed: RingBuffer::Clear is not offered in singleWriterOverwrite mode: the writer keeps the newest elements`. `Newest` in another mode fails with `error: static assertion failed: RingBuffer::Newest is not offered in a ring that does not overwrite the oldest element`, and a capacity that is not a power of two fails with `error: static assertion failed: A singleWriterOverwrite RingBuffer needs a power-of-two capacity: its write count is masked into the slots`.

### Pointer Lifetime

`Front()` and `Peek(index)` return a pointer to the element in the storage. The pointer stays valid until that element is popped or dropped. A consumer reads the element through the pointer and then calls `Pop` or `Drop` to release it.

In locked mode the caller makes sure that no other context pops or drops the element while the pointer is in use: either one consumer context runs, or the caller holds a critical section. A producer never moves an element, so a push does not invalidate the pointer.

The singleWriterOverwrite mode offers no pointer: the writer can overwrite the place while the reader reads it, so `Newest(index)` returns a copy instead. A copy is one whole element and never a mix of two.

### Cost of the Modes

Each operation is measured as its own function. The function takes the ring by reference, is `noinline`, and makes one call of the operation: `Push(value)`, `Front()` with `Drop(1)` when a front exists, `Pop()`, or `TryPop(out)`; the singleWriterOverwrite rows add `TryPush(value)` and `Newest(index)`. The figure is the text of the function in its object file, with the functions it calls out of line, and the stubbed critical section of a port left out. The object is built with `-std=c++23 -mthumb -ffunction-sections -fdata-sections -fno-exceptions -fno-rtti -Wall -Wextra -Werror`, once per optimisation and per CPU (the Cortex-M4 with `-mfpu=fpv4-sp-d16 -mfloat-abi=hard`), with the single-core form of the cursors, by arm-none-eabi-g++ 15.2.1 (Arm GNU Toolchain 15.2.Rel1). The figures are bytes of text only: a ring's RAM is the storage and the indexes, shown in the size table of the module.

Each cell is the text in bytes of the operation of the ring, as the method above measures it. The method is not a test of the repository: the size table of the module (`.test/size/Size.cmake`) measures whole programs of a ring of 64 bytes, and its rows do not give these figures.

| Mode | Operation | Cortex-M0+ `-Os` | Cortex-M4 `-Os` | Cortex-M0+ `-O2` | Cortex-M4 `-O2` |
|---|---|---:|---:|---:|---:|
| `locked`, `callerLocked` | `Push(value)` | 26 | 26 | 26 | 26 |
| `locked`, `callerLocked` | `Front()` and `Drop(1)` | 30 | 30 | 34 | 26 |
| `locked`, `callerLocked` | `Pop()` | 32 | 30 | 32 | 26 |
| `locked`, `callerLocked` | `TryPop(out)` | 34 | 34 | 36 | 38 |
| `singleWriter` | `Push(value)` | 32 | 32 | 36 | 34 |
| `singleWriter` | `Front()` and `Drop(1)` | 64 | 60 | 82 | 60 |
| `singleWriter` | `Pop()` | 32 | 34 | 36 | 34 |
| `singleWriter` | `TryPop(out)` | 38 | 36 | 38 | 36 |
| `singleWriterOverwrite` | `Push(value)` | 14 | 18 | 16 | 16 |
| `singleWriterOverwrite` | `Newest(index)` | 18 | 18 | 18 | 18 |
| `singleWriterOverwrite` | `TryPush(value)` | 16 | 20 | 18 | 18 |

`Pop()` returns a `Result<uint8>`, so its cells carry the cost of that return. `locked` and `callerLocked` have the same figures, because the critical section is the only difference between them and a stubbed section is empty. The singleWriter `Front()` and `Drop(1)` is the largest operation of the table in every build. The singleWriterOverwrite mode's `Push(value)` and `Newest(index)` are measured by the module's whole-program size rows, not by this table.

### RingBuffer API Reference

The last four rows exist only in a ring with `RingMarks::transactional`. The members that remove the oldest element (`Pop`, `Pop(span)`, `TryPop`, `Drop`), the members that look at it (`Front`, `Peek`, `operator[]`, `PeekMultiple`) and the count members (`Size`, `IsFull`, `IsEmpty`, `GetFreeSpace`) are not offered in singleWriterOverwrite mode, which offers `Newest`.

| Method | Return | Description |
|---|---|---|
| `Push(const ElementType&)` | `ResultStatus` | Push element by const reference; the element is copied once, into its slot. Returns `ResultStatus::filled` if full, `ResultStatus::notReady` if the storage is not ready. In singleWriterOverwrite mode a full ring overwrites the oldest element and returns `ok`. |
| `Push(const ElementType*)` | `ResultStatus` | Push element by pointer. Returns `ResultStatus::error` if null, `ResultStatus::notReady` if the storage is not ready. |
| `Push(std::span<const ElementType>)` | `uint16` | Push as many elements as fit. Returns the count pushed (0 if the storage is not ready). Not offered in singleWriterOverwrite mode. |
| `TryPush(const ElementType&)` | `bool` | Push one element. Returns false when the ring is full or not ready. Inline. In singleWriterOverwrite mode it returns false only when the storage is not ready. |
| `Newest(index)` | `ElementType` | The element at `index` from the newest (`0` is the newest), copied out of the storage. The index is 32-bit. SingleWriterOverwrite only. |
| `Emplace(fill)` | `ResultStatus` | Build the element in its free slot: `fill` receives an `ElementType&`, and the slot is published when it returns. Returns `ResultStatus::filled` if full (`fill` is not called), `ResultStatus::notReady` if the storage is not ready. Locked and callerLocked only. See [Members by Mode](#members-by-mode). |
| `Pop()` | `Result<ElementType>` | Remove and return the oldest element. Returns `ResultStatus::empty` if empty, and `ResultStatus::busy` (nothing removed) while elements are marked by `MarkRead`; call `CommitReads` or `RollbackReads` first. |
| `Pop(std::span<ElementType>)` | `uint16` | Remove up to `out.size()` oldest elements into `out`. Returns the count, 0 while elements are marked. |
| `TryPop(ElementType&)` | `bool` | Remove the oldest element into the reference. Returns false when the ring is empty or marked reads are uncommitted. |
| `Front()` | `const ElementType*` | The oldest element in place, or `nullptr` when empty. See [Pointer Lifetime](#pointer-lifetime). |
| `Peek()` | `Result<ElementType>` | Return the oldest element without removing it. Returns `ResultStatus::empty` if empty. |
| `Peek(index)` | `const ElementType*` | The element at `index` (0 = oldest) in place, or `nullptr` when `index` is not held. |
| `Front()` on a non-const ring (locked and callerLocked only) | `ElementType*` | The oldest element in place, for update: the caller may write it. The index read takes the section of a locked ring, as the const form does. The caller keeps the element from being popped while it writes it. |
| `Peek(index)` on a non-const ring (locked and callerLocked only) | `ElementType*` | The element at `index` in place, for update, under the same rules as `Front()`. |
| `Drop(count)` | `uint16` | Remove up to `count` oldest elements and return how many. Returns 0 while elements are marked. |
| `Rebind(std::span<ElementType>)` | `ResultStatus` | Run-time capacity form only: give an empty ring a new span. Returns `ResultStatus::busy` while it holds elements or marks, and `ResultStatus::invalidParameter` above 65535 elements. See [Run-Time Capacity](#run-time-capacity). |
| `WriteAhead(offset, std::span<const ElementType>)` | `uint16` | Copy elements `offset` places past the held ones, without counting them. Returns the count copied. Locked and callerLocked only. See [Writing Ahead](#writing-ahead). |
| `PublishAhead(count)` | `uint16` | Count up to `count` places written ahead, at most the free space. Returns the count. Locked and callerLocked only. |
| `PeekMultiple(out, count, offset)` | `uint16` | Copy up to `count` elements starting at `offset` into `out`. Returns actual count. |
| `operator[](uint16)` | `ElementType` | Access element by index (0 = oldest). Asserts if out of range. |
| `IsFull()` | `bool` | True if buffer is at capacity. |
| `IsEmpty()` | `bool` | True if buffer has no elements. |
| `Size()` | `uint16` | Current number of elements. |
| `MaxSize()` | `uint32` | Buffer capacity: the template parameter, or the length of the span in the [run-time capacity](#run-time-capacity) form. |
| `GetFreeSpace()` | `uint16` | Number of elements that can still be pushed. |
| `Ready()` | `bool` | Whether the storage has its memory: always for `Memory::Inside`, once the heap gave the block for `Memory::PinnedFromHeap`, and when the span holds the capacity for `Memory::External`. A ring that is not ready refuses its writes and holds no elements. |
| `Clear()` | `void` | Remove all elements and marks. Not offered in singleWriter mode. |
| `MarkRead(count)` | `ResultStatus` | Mark `count` elements as tentatively read. Returns `ResultStatus::error` (nothing marked) if `count` exceeds the unmarked elements. |
| `CommitReads()` | `void` | Remove all elements marked by `MarkRead`. |
| `RollbackReads()` | `void` | Cancel all uncommitted marks. |
| `GetUncommittedCount()` | `uint16` | Number of elements currently marked but not committed. |

---

## PacketQueue

```cpp
template<std::size_t SlotBytes, uint16 Slots, typename Policy = Memory::Inside, RingAccess Access = RingAccess::locked>
class PacketQueue;
```

A queue of `Slots` packets. Each packet is at most `SlotBytes` bytes long, and each slot keeps the length of its packet and one flags byte. The length is a `uint8` when `SlotBytes` is 255 or less, and a `uint16` otherwise. The queue takes the `locked`, `singleWriter` and `callerLocked` modes and the same storage policies as a ring; the `singleWriterOverwrite` window is a ring mode only.

```cpp
PacketQueue<64, 8> packets; // up to 8 packets of 64 bytes

const uint8 command[] = {0x01, 0x02, 0x03};
packets.Push(std::span<const uint8>(command), 0x00); // the flags byte of the packet

std::span<const uint8> packet;
uint8 flags = 0;
if (packets.Front(packet, flags) == ResultStatus::ok) {
    // packet.size() == 3, packet[2] == 0x03
}

packets.Pop();
```

| Method | Return | Description |
|---|---|---|
| `Push(std::span<const uint8>, uint8 flags)` | `ResultStatus` | Put a packet at the back. `messageTooLong` when it is longer than a slot, `busy` when the queue is full. |
| `Front(packet, flags)` | `ResultStatus` | The oldest packet as a span, in place, and its flags. `empty` when there is no packet. |
| `Peek(index, packet, flags)` | `ResultStatus` | The packet at `index` (0 = oldest) as a span, in place. `outOfRange` when `index` is not held. |
| `Pop()` | `ResultStatus` | Remove the oldest packet. `empty` when there is none. |
| `Drop(count)` | `uint16` | Remove up to `count` oldest packets and return how many. |
| `DropFlagged(flag)` | `uint16` | Remove every packet whose flags have the bit `flag`, keep the others in their order, and return how many were removed. Not offered in singleWriter mode. |
| `Count()`, `Full()`, `Empty()` | `uint16`, `bool`, `bool` | The number of packets held, and whether there are none or the maximum. |
| `Clear()` | `void` | Remove all packets by resetting the cursor; the bytes stay in the storage. Not offered in singleWriter mode. |
| `Ready()` | `bool` | Whether the three arrays have their memory (see `RingBuffer`'s `Ready()`). A queue that is not ready refuses its pushes and holds no packets. |

`DropFlagged` rewrites the packets and the count of the queue, which the producer must not change during the call. It is offered in locked mode, where the call holds a critical section for its whole run, and in callerLocked mode, where the caller keeps any push out during the call. In singleWriter mode the producer owns the head, so the consumer drops packets with `Drop`.

```cpp
PacketQueue<64, 8, Memory::Inside, RingAccess::locked> queue;

const uint8 urgent[] = {0xEE};
const uint8 normal[] = {0x11};
queue.Push(std::span<const uint8>(urgent), 0x01);
queue.Push(std::span<const uint8>(normal), 0x00);

uint16 dropped = queue.DropFlagged(0x01); // the urgent packet is dropped, the normal one stays
```

A packet queue with `Memory::External` takes three memory blocks: the bytes of `Slots` slots, and the lengths and the flags of `Slots` entries each. In singleWriter mode the blocks hold `Slots + 1` slots and entries, because that mode keeps one slot empty for its indexes.

```cpp
// Eight slots of 64 bytes are held, so the memory needs eight slots.
uint8 bytes[8 * 64];
uint8 lengths[8];
uint8 flags[8];

PacketQueue<64, 8, Memory::External, RingAccess::callerLocked> queue{
    std::span<uint8>(bytes),
    std::span<uint8>(lengths),
    std::span<uint8>(flags)};
```

---

## VariableRecordQueue

```cpp
template<typename Header, std::size_t Bytes, typename Policy = Memory::Inside>
class VariableRecordQueue;
```

A queue of whole records in one budget of `Bytes` bytes. A record is a `Header`, which must be trivially copyable, then the 16-bit length of its data, then the data. A record takes `recordOverhead` bytes before its data, which is `sizeof(Header) + 2`, and its data is at most 65535 bytes. The header and the length are copied with `memcpy`, so a record may start at any address, and a header of any size is allowed. The queue takes the storage policies of a ring: `Memory::Inside` by default, or `Memory::External` with a span of `Bytes` bytes that the caller keeps.

```cpp
struct Sender {
    uint8 address[4];
    uint16 port;
};

VariableRecordQueue<Sender, 256> queue; // 256 bytes of records

const Sender sender{{192, 168, 1, 7}, 5353};
const uint8 command[] = {0x01, 0x02, 0x03};
queue.Push(sender, std::span<const uint8>(command));

Sender from;
std::span<const uint8> data;
if (queue.Front(from, data) == ResultStatus::ok) {
    // from.port == 5353, data.size() == 3
}

queue.Pop();
```

| Method | Return | Description |
|---|---|---|
| `Push(const Header&, std::span<const uint8>)` | `ResultStatus` | Put a record at the back. `messageTooLong` when the data is longer than 65535 bytes, `notReady` when the storage has no memory, and `busy` when the record does not fit in the bytes that are left. A refused record leaves the others as they were. |
| `Front(Header&, std::span<const uint8>&)` | `ResultStatus` | The oldest record: its header is copied out, and its data is a span of the storage that stays valid until `Pop()` or `Clear()`. `empty` when there is no record. |
| `Pop()` | `void` | Remove the oldest record and move the others down. Does nothing when the queue is empty. |
| `Empty()` | `bool` | Whether no record is held. |
| `Clear()` | `void` | Remove every record. The bytes stay in the storage. |
| `Ready()` | `bool` | Whether the storage has its memory. A queue that is not ready holds no records and refuses its pushes. |
| `recordOverhead` | `std::size_t` | The bytes of a record before its data: `sizeof(Header) + 2`. |

The queue is not thread-safe, and it takes no critical section: the caller serializes every access, and a call from an interrupt needs the caller to hold a section across it.

The receive queue of a UDP socket in the TCP/IP stack is a `VariableRecordQueue` of the sender's `Endpoint`, so each datagram takes its 8-byte record header and its data.

```cpp
// A budget of 40 bytes holds one record of 32 bytes of data, after the 8-byte record header of a 6-byte header.
uint8 memory[40];
VariableRecordQueue<Sender, 40, Memory::External> queue{std::span<uint8>(memory)};
```

---

## Thread Safety

A `locked` ring or queue takes `System::CriticalSection(true/false)` around each call, so it is safe to use from an interrupt or from a concurrent context in a bare-metal or RTOS environment. A bulk call holds one critical section for the whole copy.

A `singleWriter` ring or queue is safe for one producer context and one consumer context, with no critical section. The producer is the only context that changes the head, and the consumer is the only context that changes the tail. The mode is not safe for more than one producer or more than one consumer.

A `singleWriterOverwrite` ring is safe for one producer context and one consumer context, with no critical section. The producer is the only context that changes the write index, and it overwrites the oldest place of the window when the window is full. The consumer reads whole elements with `Newest`. The window can be mixed while it is written, and a reader that needs an exact window masks the producer's interrupt. The mode is not safe for more than one producer or more than one consumer.

A `callerLocked` ring or queue takes no critical section. The caller is responsible for serializing every call, for example by holding its own section or by running in one thread.
