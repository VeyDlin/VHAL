#pragma once
#include <System/System.h>
#include <Utilities/Buffer/CopyBytes.h>
#include <Utilities/Buffer/RingIndexes.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Memory/Storage.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <bit>
#include <concepts>
#include <cstring>
#include <limits>
#include <type_traits>
#include <span>
#include <utility>

// winbase.h defines a Win16 GetFreeSpace macro. It is undefined here and not restored, so GetFreeSpace() stays callable after windows.h.
#undef GetFreeSpace


// The BufferSize of a RingBuffer whose capacity is the length of the span it is given at run time.
inline constexpr uint32 CapacityFromSpan = 0U;


// A ring of BufferSize elements in one of the access modes of RingAccess. Policy says where the elements are kept (Memory::Inside,
// Memory::PinnedFromHeap or Memory::External). A ring holds BufferSize elements in every mode.
//
// The locked and callerLocked modes keep a read index and a count, so their storage holds BufferSize elements. The singleWriter mode
// keeps head and tail indexes (RingIndexes), which leave one slot empty: its storage holds BufferSize + 1 elements, and
// Memory::External needs that many. The singleWriter mode is for one producer context, which calls Push, and one consumer context, which
// calls every other member; it takes no critical section. The callerLocked mode takes no critical section either, and the caller
// serializes every access.
//
// The singleWriterOverwrite mode is a window of the newest BufferSize elements. One producer context calls Push, which overwrites the
// oldest element when the ring is full instead of refusing; one consumer context calls Newest, which copies the element at an index
// from the newest. It keeps one 32-bit write count and a power-of-two mask, so its storage holds exactly BufferSize elements, its
// capacity may pass the 16-bit indexes of the other modes, and it takes no critical section. The reader never takes a pointer,
// because the writer can overwrite the element while the reader reads it: Newest returns a copy.
//
// The pointers from Front() and Peek(index) stay valid until the element is popped or dropped. In locked mode the caller makes sure no
// other context pops meanwhile.
//
// Marks is RingMarks::transactional for a ring whose reads are transactional: MarkRead, CommitReads, RollbackReads and
// GetUncommittedCount exist only then. A ring with RingMarks::none has no mark count and no check of one.
//
// BufferSize may be CapacityFromSpan: the capacity is then the length of the span the caller gives, with Memory::External, in the locked
// and callerLocked modes. Such a ring is ready when its span holds 1 to 65535 elements, and Rebind gives an empty ring a new span.
// Every other member behaves as for a fixed ring of the same capacity.
//
// WriteAhead copies elements past the held ones without counting them, and PublishAhead counts elements that were written ahead. A
// caller writes the ranges it needs, in any order, and then publishes them in one step, so a consumer that holds elements can read
// them while the producer is still filling the ranges behind them.
template <
	typename ElementType,
	uint32 BufferSize,
	typename Policy = Memory::Inside,
	RingAccess Access = RingAccess::locked,
	RingMarks Marks = RingMarks::none>
class RingBuffer {
	// 0 is CapacityFromSpan, so a ring of size 0 with another policy than Memory::External is the run-time form, which is refused here.
	static_assert(
		BufferSize != CapacityFromSpan || std::is_same_v<Policy, Memory::External>,
		"RingBuffer with size 0 is forbidden: 0 is CapacityFromSpan, the run-time capacity form, which takes Memory::External");
	static_assert(
		BufferSize != CapacityFromSpan || Access == RingAccess::locked || Access == RingAccess::callerLocked,
		"the run-time capacity form is offered in the locked and callerLocked modes only");
	static_assert(
		Access != RingAccess::singleWriter || BufferSize < std::numeric_limits<uint16>::max(),
		"A singleWriter RingBuffer keeps N + 1 indexes: N must be below 65535");
	static_assert(
		Access != RingAccess::singleWriterOverwrite || std::has_single_bit(BufferSize),
		"A singleWriterOverwrite RingBuffer needs a power-of-two capacity: its write count is masked into the slots");
	static_assert(
		Access != RingAccess::singleWriterOverwrite || std::is_trivially_copyable_v<ElementType>,
		"A singleWriterOverwrite RingBuffer needs a trivially copyable element: the writer and the reader access one slot as a whole value");
	static_assert(
		Access != RingAccess::singleWriterOverwrite || sizeof(ElementType) <= sizeof(uint32),
		"A singleWriterOverwrite RingBuffer needs an element of at most 32 bits, so one slot access is one bus access");
	static_assert(
		Access != RingAccess::singleWriterOverwrite || Marks == RingMarks::none,
		"A singleWriterOverwrite RingBuffer has no marked reads: the writer overwrites elements instead of removing them");


private:
	static constexpr bool transactional = Marks == RingMarks::transactional;
	static constexpr bool isOverwrite = Access == RingAccess::singleWriterOverwrite;
	static constexpr bool isRuntimeCapacity = BufferSize == CapacityFromSpan;
	static constexpr uint32 maxRuntimeCapacity = 65535U;

	using Cursor = std::conditional_t<
		isOverwrite,
		OverwriteIndexes,
		RingCursor<Access == RingAccess::singleWriter, transactional>>;

	// The overwrite mode counts to 2^32, so its slot count and capacity can pass the 16-bit indexes of the other cursors. The other
	// modes keep the uint16 slot count they always had, and their code is the same.
	using SlotCount = std::conditional_t<isOverwrite, uint32, uint16>;

	static constexpr bool isLocked = Access == RingAccess::locked;
	static constexpr SlotCount slotCount = static_cast<SlotCount>(Cursor::SlotCount(BufferSize));
	static constexpr uint32 overwriteMask = BufferSize - 1;

	// The host tests of the overwrite mode set the 32-bit count, so a test can reach its wrap without 2^32 pushes.
	friend struct RingBufferTestAccess;

	// The cursor comes before the storage, so the indexes of a ring lie in front of its elements in every mode.
	Cursor cursor;
	typename Policy::template Storage<ElementType, slotCount> storage;

	// A small trivially copyable element is passed by value, which is smaller than a reference at -Os; any other element by const
	// reference, so that it is not copied to the call.
	using PushArgument = std::conditional_t<
		std::is_trivially_copyable_v<ElementType> && sizeof(ElementType) <= sizeof(void*),
		ElementType,
		const ElementType&>;


public:
	// The storage is value-initialized here and only here, so a static ring is constant-initialized and needs no start-up code.
	constexpr RingBuffer()
		: storage() {
	}


	RingBuffer(const RingBuffer&) = default;
	RingBuffer& operator=(const RingBuffer&) = default;


	// A move takes the elements with the storage. The source is left empty, so its indexes and marks are reset with them.
	constexpr RingBuffer(RingBuffer&& other) noexcept
		: cursor(other.cursor)
		, storage(std::move(other.storage)) {
		other.cursor.Reset();
	}


	RingBuffer& operator=(RingBuffer&& other) noexcept {
		if (this != &other) {
			storage = std::move(other.storage);
			cursor = other.cursor;
			other.cursor.Reset();
		}

		return *this;
	}


	// The arguments go to the policy's storage, for example the memory of Memory::External.
	template <typename... Arguments>
		requires(
			sizeof...(Arguments) > 0
			&& std::constructible_from<
				typename Policy::template Storage<ElementType, Cursor::SlotCount(BufferSize)>,
				Arguments...>)
	explicit RingBuffer(Arguments&&... arguments)
		: storage(std::forward<Arguments>(arguments)...) {
	}


	// Whether the storage has its memory: always for Memory::Inside, once the heap has given the block for Memory::PinnedFromHeap, and when the
	// span holds Capacity elements for Memory::External. A run-time ring is ready when its span holds 1 to 65535 elements. A ring that is not
	// ready refuses its writes and holds no elements.
	bool Ready() const {
		if constexpr (isRuntimeCapacity) {
			return storage.Size() >= 1 && storage.Size() <= maxRuntimeCapacity;
		} else {
			return storage.Ready();
		}
	}


	// Producer: pushes one element at the back. In the singleWriterOverwrite mode it overwrites the oldest element when the ring is
	// full; every other mode refuses a full ring with filled.
	ResultStatus Push(const ElementType& inElement) {
		if (!Ready()) {
			return ResultStatus::notReady;
		}

		if constexpr (isOverwrite) {
			WriteOverwrite(inElement);
			return ResultStatus::ok;
		} else {
			EnterSection();
			uint16 writeSlot = 0;
			if (FullAt(writeSlot)) {
				LeaveSection();
				return ResultStatus::filled;
			}

			storage.Data()[writeSlot] = inElement;
			ProduceOneAt(writeSlot);
			LeaveSection();

			return ResultStatus::ok;
		}
	}


	// Run-time capacity form only, with Memory::External in the locked and callerLocked modes. Gives the ring a new span. It is refused with
	// busy while the ring holds elements or marked reads, and with invalidParameter when the span holds more than 65535 elements; a refused
	// call leaves the ring as it was. An empty span is allowed and leaves the ring not ready. On ok the read index starts at 0.
	ResultStatus Rebind(std::span<ElementType> memory) requires(isRuntimeCapacity) {
		if (memory.size() > maxRuntimeCapacity) {
			return ResultStatus::invalidParameter;
		}

		EnterSection();
		if (Size() > 0 || MarksPending()) {
			LeaveSection();
			return ResultStatus::busy;
		}

		storage = typename Policy::template Storage<ElementType, slotCount>(memory);
		cursor.Reset();
		LeaveSection();

		return ResultStatus::ok;
	}


	// Producer: builds the element in its slot. fill is called with the free slot, and the slot is published when fill returns, so no
	// element is built outside the ring. Returns filled when the ring is full, and notReady when it is not ready. fill runs inside the
	// critical section of a locked ring, so it must not call the ring. Offered in the locked and callerLocked modes only.
	template <typename Fill>
	ResultStatus Emplace(Fill&& fill) requires(Access != RingAccess::singleWriter && !isOverwrite) {
		if (!Ready()) {
			return ResultStatus::notReady;
		}

		EnterSection();
		uint16 writeSlot = 0;
		if (RoomAt(writeSlot) == 0) {
			LeaveSection();
			return ResultStatus::filled;
		}

		fill(storage.Data()[writeSlot]);
		ProduceOneAt(writeSlot);
		LeaveSection();

		return ResultStatus::ok;
	}


	// Producer: pushes the element that the pointer points to. A null pointer is an error.
	ResultStatus Push(const ElementType* const inElement) {
		if (!inElement) {
			return ResultStatus::error;
		}

		return Push(*inElement);
	}


	// Producer: pushes as many of elements as fit and returns how many were pushed. The whole copy runs in one critical section, where a
	// Push() per element would take one each. The copy is at most two segments: up to the end of the buffer and from its start. Not
	// offered in the singleWriterOverwrite mode, where a bulk push would overwrite more of the window than it holds.
	uint16 Push(std::span<const ElementType> elements) requires(!isOverwrite) {
		if (!Ready()) {
			return 0;
		}

		EnterSection();

		uint16 writeSlot = 0;
		uint32 count = static_cast<uint32>(elements.size());
		uint32 freeSpace = RoomAt(writeSlot);
		if (count > freeSpace) {
			count = freeSpace;
		}

		uint32 writeIndex = writeSlot;
		uint32 firstSegment = Slots() - writeIndex;
		if (firstSegment > count) {
			firstSegment = count;
		}

		ElementType* items = storage.Data();
		CopyElements(elements.data(), firstSegment, &items[writeIndex]);
		if (count > firstSegment) {
			CopyElements(elements.data() + firstSegment, count - firstSegment, items);
		}
		ProduceAt(writeSlot, static_cast<uint16>(count));
		LeaveSection();

		return static_cast<uint16>(count);
	}


	// Producer: pushes one element, or returns false when the ring is full or not ready. One index is read and one is written, and the
	// function is inline: it is the per-element form for a hot path, where the Result of Push and the bulk forms cost code. In the
	// singleWriterOverwrite mode it returns false only when the storage is not ready.
	_AInline bool TryPush(PushArgument inElement) {
		if (!Ready()) {
			return false;
		}

		if constexpr (isOverwrite) {
			WriteOverwrite(inElement);
			return true;
		} else {
			EnterSection();
			uint16 writeSlot = 0;
			if (RoomAt(writeSlot) == 0) {
				LeaveSection();
				return false;
			}

			storage.Data()[writeSlot] = inElement;
			ProduceOneAt(writeSlot);
			LeaveSection();
			return true;
		}
	}


	// Consumer: takes the oldest element into outElement, and returns false when there is none or a marked read is uncommitted. The
	// per-element form of Pop(). In the singleWriterOverwrite mode there is no oldest element to take, and the member is not offered.
	bool TryPop(ElementType& outElement) requires(!isOverwrite) {
		EnterSection();
		if (MarksPending()) {
			LeaveSection();
			return false;
		}

		uint16 readSlot = 0;
		if (cursor.Empty(readSlot)) {
			LeaveSection();
			return false;
		}

		outElement = storage.Data()[readSlot];
		ConsumeOneAt(readSlot);
		LeaveSection();
		return true;
	}


	// Consumer: pops the oldest element. Not offered in the singleWriterOverwrite mode: its window is read from the newest.
	Result<ElementType> Pop() requires(!isOverwrite) {
		EnterSection();
		// Marked elements must stay in place until CommitReads or RollbackReads
		if (MarksPending()) {
			LeaveSection();
			return ResultStatus::busy;
		}

		uint16 readSlot = 0;
		if (cursor.Empty(readSlot)) {
			LeaveSection();
			return ResultStatus::empty;
		}

		ElementType data = storage.Data()[readSlot];
		ConsumeOneAt(readSlot);
		LeaveSection();

		return data;
	}


	// Consumer: pops up to out.size() elements into out and returns how many were popped. Like Pop(), it refuses with 0 while marked reads
	// are uncommitted. The copy runs in one critical section, in at most two segments, so keep out to what the caller can afford
	// to copy with interrupts masked.
	uint16 Pop(std::span<ElementType> out) requires(!isOverwrite) {
		EnterSection();
		// Marked elements must stay in place until CommitReads or RollbackReads
		if (MarksPending()) {
			LeaveSection();
			return 0;
		}

		uint16 readSlot = 0;
		uint32 count = static_cast<uint32>(out.size());
		uint32 held = AvailableAt(readSlot);
		if (count > held) {
			count = held;
		}

		uint32 firstSegment = Slots() - readSlot;
		if (firstSegment > count) {
			firstSegment = count;
		}

		ElementType* items = storage.Data();
		CopyElements(&items[readSlot], firstSegment, out.data());
		CopyElements(items, count - firstSegment, out.data() + firstSegment);
		ConsumeAt(readSlot, static_cast<uint16>(count));
		LeaveSection();

		return static_cast<uint16>(count);
	}


	// Consumer: removes up to count of the oldest elements without copying them, and returns how many were removed. Like Pop(), it
	// removes nothing while marked reads are uncommitted. Not offered in the singleWriterOverwrite mode.
	_AInline uint16 Drop(uint16 count) requires(!isOverwrite) {
		EnterSection();
		uint16 dropped = DropAt(count);
		LeaveSection();

		return dropped;
	}


	// Producer, run-time capacity form or fixed locked and callerLocked rings: copies elements into the free places behind the held ones,
	// starting at offset places past the held end, and counts none of them. Returns how many were copied: 0 when offset is at or past the
	// free space, and fewer than elements.size() when the free space ends first. The places are not defined until PublishAhead counts them,
	// so a caller writes the places it needs and publishes them in order. A copy may wrap the end of the storage. Popping held elements does
	// not move the written places: they are counted from the held end, which stays where the publish starts.
	//
	// The caller is the only producer from the first WriteAhead until its PublishAhead, and does not call Clear or Rebind in between. The
	// locked modes take a critical section per call, not across the two, so a Push or a Clear in between moves the held end, and the
	// places written ahead then lie at another offset. Pops in between are allowed.
	uint16 WriteAhead(uint16 offset, std::span<const ElementType> elements)
		requires(Access != RingAccess::singleWriter && !isOverwrite && std::is_trivially_copyable_v<ElementType>) {
		if (!Ready()) {
			return 0;
		}

		EnterSection();
		uint16 readSlot = 0;
		uint32 held = AvailableAt(readSlot);
		uint32 freeSpace = Capacity() - held;
		if (offset >= freeSpace) {
			LeaveSection();
			return 0;
		}

		uint32 count = static_cast<uint32>(elements.size());
		uint32 room = freeSpace - offset;
		if (count > room) {
			count = room;
		}

		uint16 writeSlot = Cursor::Advance(readSlot, held + offset, Slots());
		uint32 firstSegment = Slots() - writeSlot;
		if (firstSegment > count) {
			firstSegment = count;
		}

		ElementType* items = storage.Data();
		CopyElements(elements.data(), firstSegment, &items[writeSlot]);
		if (count > firstSegment) {
			CopyElements(elements.data() + firstSegment, count - firstSegment, items);
		}
		LeaveSection();

		return static_cast<uint16>(count);
	}


	// Producer, locked and callerLocked rings: counts up to count elements that were written ahead behind the held ones, and returns how
	// many were counted. At most the free space is counted. The places are taken as they are: what was not written before is undefined.
	uint16 PublishAhead(uint16 count) requires(Access != RingAccess::singleWriter && !isOverwrite) {
		if (!Ready()) {
			return 0;
		}

		EnterSection();
		uint16 writeSlot = 0;
		uint16 freeSpace = RoomAt(writeSlot);
		uint16 published = count < freeSpace ? count : freeSpace;
		ProduceAt(writeSlot, published);
		LeaveSection();

		return published;
	}


	// Consumer, singleWriter only: the oldest contiguous run of held elements, in place. The run goes from the read slot up to the end of
	// the storage or to the newest held element, whichever comes first, so a run that wraps is two calls. The producer writes only the free
	// slots, so the run holds until Drop removes it.
	std::span<const ElementType> ContiguousRun() const requires(Access == RingAccess::singleWriter) {
		if (!storage.Ready()) {
			return std::span<const ElementType>();
		}

		uint16 readSlot = 0;
		uint32 held = cursor.Available(BufferSize, readSlot);
		uint32 toEnd = static_cast<uint32>(slotCount) - readSlot;
		if (held > toEnd) {
			held = toEnd;
		}

		return std::span<const ElementType>(storage.Data() + readSlot, held);
	}


	// Consumer: the oldest element, in place, or nullptr when the ring is empty. Marked elements are included.
	const ElementType* Front() const requires(!isOverwrite) {
		EnterSection();
		uint16 readSlot = 0;
		if (cursor.Empty(readSlot)) {
			LeaveSection();
			return nullptr;
		}

		const ElementType* item = &storage.Data()[readSlot];
		LeaveSection();

		return item;
	}


	// Consumer: the element at index (0 is the oldest), in place, or nullptr when index is not held.
	const ElementType* Peek(uint16 index) const requires(!isOverwrite) {
		EnterSection();
		uint16 readSlot = 0;
		if (index >= AvailableAt(readSlot)) {
			LeaveSection();
			return nullptr;
		}

		const ElementType* item = &storage.Data()[Cursor::Advance(readSlot, index, Slots())];
		LeaveSection();

		return item;
	}


	// Consumer, in place and for update: the oldest element, or nullptr when the ring is empty. Offered in the locked and callerLocked
	// modes. The section of a locked ring covers the read of the indexes, as for Front() const; the element is not guarded after the call,
	// so the caller keeps it from being popped or dropped while it updates the element (in a locked ring, by holding the section).
	ElementType* Front() requires(Access != RingAccess::singleWriter && !isOverwrite) {
		return const_cast<ElementType*>(std::as_const(*this).Front());
	}


	// Consumer, in place and for update: the element at index (0 is the oldest), or nullptr when index is not held. The same rules as
	// Front() apply.
	ElementType* Peek(uint16 index) requires(Access != RingAccess::singleWriter && !isOverwrite) {
		return const_cast<ElementType*>(std::as_const(*this).Peek(index));
	}


	// Consumer: the element at index from the newest, where 0 is the newest element and BufferSize - 1 is the oldest place of the
	// window, copied out. Offered in the singleWriterOverwrite mode only. The writer can overwrite the slot while the reader reads it,
	// so this returns a copy and never a pointer. Before BufferSize elements have been pushed, the places of the window that hold no
	// element yet read as zero, as long as the ring has not been reused since it was constructed. An index at or above BufferSize is
	// not allowed. The function is inline: it is the per-sample form of a hot path, and inlining lets the compiler fold the index of
	// the caller with the write count.
	_AInline ElementType Newest(uint32 index) const {
		static_assert(
			isOverwrite,
			"RingBuffer::Newest is not offered in a ring that does not overwrite the oldest element");

		if (!storage.Ready()) {
			return ElementType{};
		}

		uint32 published = LoadPublished(cursor.count);
		return LoadSlot(storage.Data()[OverwriteIndexes::NewestSlot(published, index, overwriteMask)]);
	}


	// A run-time ring that is not ready holds nothing and has no capacity: it is empty and not full, and it refuses every write. A caller
	// that pushes until IsFull() checks Ready() first.
	bool IsFull() const requires(!isOverwrite) {
		return Capacity() > 0 && Size() == Capacity();
	}


	bool IsEmpty() const requires(!isOverwrite) {
		return Size() == 0;
	}


	// Empties the ring by resetting its cursor, marks included. The elements stay in the storage and are not zeroed: nothing reads a slot
	// the cursor does not hold.
	void Clear() {
		static_assert(
			Access != RingAccess::singleWriter,
			"RingBuffer::Clear is not offered in singleWriter mode: the consumer empties the ring with Drop(Size())");
		static_assert(
			Access != RingAccess::singleWriterOverwrite,
			"RingBuffer::Clear is not offered in singleWriterOverwrite mode: the writer keeps the newest elements");

		EnterSection();
		cursor.Reset();
		LeaveSection();
	}


	uint16 Size() const requires(!isOverwrite) {
		return cursor.Size(Capacity());
	}


	// The capacity in elements: BufferSize, or the length of the span in the run-time form.
	constexpr uint32 MaxSize() const {
		if constexpr (isRuntimeCapacity) {
			return static_cast<uint32>(storage.Size());
		} else {
			return BufferSize;
		}
	}


	uint16 GetFreeSpace() const requires(!isOverwrite) {
		return static_cast<uint16>(Capacity() - cursor.Size(Capacity()));
	}


	Result<ElementType> Peek() const requires(!isOverwrite) {
		EnterSection();
		uint16 readSlot = 0;
		if (AvailableAt(readSlot) == 0) {
			LeaveSection();
			return ResultStatus::empty;
		}

		ElementType data = storage.Data()[readSlot];
		LeaveSection();

		return data;
	}


	ElementType operator[](uint16 inIndex) const requires(!isOverwrite) {
		EnterSection();
		uint16 readSlot = 0;
		uint16 held = AvailableAt(readSlot);
		SystemAssert(inIndex < held);

		ElementType data = storage.Data()[Cursor::Advance(readSlot, inIndex, Slots())];
		LeaveSection();

		return data;
	}


	// Peek at multiple elements without removing them
	// Returns actual number of elements peeked (may be less than requested)
	// The copy is at most two runs, up to the end of the storage and from its start, so a peek that wraps is two copies.
	uint16 PeekMultiple(ElementType* outBuffer, uint16 count, uint16 offset = 0) const requires(!isOverwrite) {
		EnterSection();

		uint16 readSlot = 0;
		uint16 size = AvailableAt(readSlot);
		// Can't peek more than we have
		if (offset >= size) {
			LeaveSection();
			return 0;
		}

		uint16 available = size - offset;
		uint16 toPeek = (count < available) ? count : available;

		uint16 startSlot = Cursor::Advance(readSlot, offset, Slots());
		uint32 firstSegment = static_cast<uint32>(Slots()) - startSlot;
		if (firstSegment > toPeek) {
			firstSegment = toPeek;
		}

		const ElementType* items = storage.Data();
		CopyElements(&items[startSlot], firstSegment, outBuffer);
		CopyElements(items, static_cast<uint32>(toPeek) - firstSegment, outBuffer + firstSegment);

		LeaveSection();
		return toPeek;
	}


	// Mark elements as read but don't remove them yet
	ResultStatus MarkRead(uint16 count) requires(transactional && !isOverwrite) {
		EnterSection();
		bool marked = cursor.MarkRead(Capacity(), count);
		LeaveSection();

		return marked ? ResultStatus::ok : ResultStatus::error;  // Can't mark more than available
	}


	// Commit all marked reads - actually remove them from buffer
	void CommitReads() requires(transactional && !isOverwrite) {
		// One step, not one per element: a whole transfer can be committed at once, and the interrupts stay masked meanwhile.
		EnterSection();
		CommitReadsAt();
		LeaveSection();
	}


	// Rollback marked reads - cancel uncommitted reads
	void RollbackReads() requires(transactional && !isOverwrite) {
		EnterSection();
		cursor.RollbackReads();
		LeaveSection();
	}


	// Get number of uncommitted reads
	uint16 GetUncommittedCount() const requires(transactional && !isOverwrite) {
		return cursor.Uncommitted();
	}


private:
	// The capacity in elements: BufferSize, or the span's length in the run-time form. Only the run-time form reads the storage for it.
	uint16 Capacity() const {
		if constexpr (isRuntimeCapacity) {
			return static_cast<uint16>(storage.Size());
		} else {
			return static_cast<uint16>(BufferSize);
		}
	}


	// The slots the cursor wraps over: the capacity, and one more in the singleWriter mode. A run-time ring has no singleWriter form.
	uint16 Slots() const {
		if constexpr (isRuntimeCapacity) {
			return Capacity();
		} else {
			return static_cast<uint16>(slotCount);
		}
	}


	// Producer: the free elements, and the slot of the next one. The run-time form takes the capacity as a value; a fixed ring takes it as a
	// template argument, so a power-of-two ring wraps with one AND.
	uint16 RoomAt(uint16& writeSlot) const {
		if constexpr (isRuntimeCapacity) {
			return cursor.Room(Capacity(), writeSlot);
		} else {
			return cursor.template Room<BufferSize>(writeSlot);
		}
	}


	// Producer: whether no element can be added, and the slot of the next one. The singleWriter form takes no count, so it is its own check.
	bool FullAt(uint16& writeSlot) const {
		if constexpr (isRuntimeCapacity) {
			return RoomAt(writeSlot) == 0;
		} else {
			return cursor.template Full<BufferSize>(writeSlot);
		}
	}


	// Producer: publishes count elements written from writeSlot.
	void ProduceAt(uint16 writeSlot, uint16 count) {
		if constexpr (isRuntimeCapacity) {
			cursor.Produce(Capacity(), writeSlot, count);
		} else {
			cursor.template Produce<BufferSize>(writeSlot, count);
		}
	}


	// Producer: publishes one element written at writeSlot.
	void ProduceOneAt(uint16 writeSlot) {
		if constexpr (isRuntimeCapacity) {
			cursor.Produce(Capacity(), writeSlot, 1);
		} else {
			cursor.template ProduceOne<BufferSize>(writeSlot);
		}
	}


	// Consumer: the held elements, and the slot of the oldest one.
	uint16 AvailableAt(uint16& readSlot) const {
		return cursor.Available(Capacity(), readSlot);
	}


	// Consumer: releases count elements from readSlot.
	void ConsumeAt(uint16 readSlot, uint16 count) {
		if constexpr (isRuntimeCapacity) {
			cursor.Consume(Capacity(), readSlot, count);
		} else {
			cursor.template Consume<BufferSize>(readSlot, count);
		}
	}


	// Consumer: releases the element at readSlot.
	void ConsumeOneAt(uint16 readSlot) {
		if constexpr (isRuntimeCapacity) {
			cursor.Consume(Capacity(), readSlot, 1);
		} else {
			cursor.template ConsumeOne<BufferSize>(readSlot);
		}
	}


	// Consumer: removes up to count of the oldest elements, unless marked reads are uncommitted.
	uint16 DropAt(uint16 count) {
		if constexpr (isRuntimeCapacity) {
			return cursor.Drop(Capacity(), count);
		} else {
			return cursor.template Drop<BufferSize>(count);
		}
	}


	// Consumer: removes the marked elements.
	void CommitReadsAt() {
		if constexpr (isRuntimeCapacity) {
			cursor.CommitReads(Capacity());
		} else {
			cursor.template CommitReads<BufferSize>();
		}
	}


	// Producer: writes one element at the slot of the count and publishes the next count. That slot is the oldest place of the window,
	// so the element it replaces is the one that leaves the window.
	void WriteOverwrite(const ElementType& element) {
		uint32 written = cursor.count.load(std::memory_order_relaxed);
		StoreSlot(storage.Data()[OverwriteIndexes::WriteSlot(written, overwriteMask)], element);
		StorePublished(cursor.count, OverwriteIndexes::Next(written));
	}


	// A slot is read and written as one whole value. The writer is an interrupt that can preempt the reader between any two
	// instructions, so a plain access would be a data race on the slot. The load and the store are relaxed: the release store of the
	// index and the acquire load of it order the slot against the index.
	static void StoreSlot(ElementType& slot, const ElementType& element) {
		std::atomic_ref<ElementType>(slot).store(element, std::memory_order_relaxed);
	}


	static ElementType LoadSlot(const ElementType& slot) {
		return std::atomic_ref<const ElementType>(slot).load(std::memory_order_relaxed);
	}


	// Copies count elements between two buffers that do not overlap. A trivially copyable type is copied by one CopyBytes call of the
	// whole count, which is one memcpy; any other type goes through std::copy_n, which uses its copy assignment. A zero count copies
	// nothing.
	static void CopyElements(const ElementType* from, std::size_t count, ElementType* to) {
		if constexpr (std::is_trivially_copyable_v<ElementType>) {
			CopyBytes(to, from, count * sizeof(ElementType));
		} else {
			std::copy_n(from, count, to);
		}
	}


	// Whether marked reads are uncommitted. A ring with no marks has none, so the check is not compiled for it.
	bool MarksPending() const {
		if constexpr (transactional) {
			return cursor.Uncommitted() > 0;
		} else {
			return false;
		}
	}


	static void EnterSection() {
		if constexpr (isLocked) {
			System::CriticalSection(true);
		}
	}


	static void LeaveSection() {
		if constexpr (isLocked) {
			System::CriticalSection(false);
		}
	}
};
