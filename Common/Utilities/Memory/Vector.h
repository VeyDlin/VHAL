#pragma once

#include <System/System.h>
#include <Utilities/Memory/Storage.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <new>
#include <type_traits>
#include <utility>

namespace Memory {

template <std::size_t CapacityLimit, typename Policy>
class String;


// A vector of up to Capacity elements, in the storage the last template argument names:
//
//     Vector<int, 8>                       Memory::Inside, the default: the elements are a member array
//     Vector<int, 8, Memory::FromHeap<>>   a block from an allocator; the block may grow past Capacity
//     Vector<int, 8, Memory::External>     the caller's span, which holds Capacity elements
//
// Capacity is the initial capacity for FromHeap and the whole capacity for Inside and External. Only FromHeap may grow past it,
// because only FromHeap has an allocator that can give a larger block. A write on a fixed vector that is full returns filled; a
// write on a storage that is not ready returns notReady. Neither crashes.
//
// FromHeap<AllocatorType, Grow> carries the allocator type: IAllocator (the default) chooses the allocator at run time through a
// pointer, and a heap type (Memory::Heap<>) called directly has no virtual table. Grow is true by default; a FromHeap vector with
// Grow false holds Capacity elements and refuses a push past them, as a fixed vector does.
//
// Front(), Back() and At() return nullptr when the container is empty or the index is past the end. operator[] has the
// precondition index < Size(); a debug build asserts it.
template <typename T, std::size_t CapacityLimit, typename Policy = Inside>
class Vector {
public:
	using ValueType = T;
	using Iterator = T*;
	using ConstIterator = const T*;

private:
	using Storage = typename Policy::template ContainerStorage<T, CapacityLimit>;

	Storage storage;
	std::size_t size = 0;

	// The most elements a buffer can hold without its byte count overflowing size_t.
	static constexpr std::size_t kMaxCapacity = static_cast<std::size_t>(-1) / sizeof(T);

public:
	// The storage is value-initialized here and only here, so a static Inside vector is constant-initialized and needs no start-up
	// code.
	constexpr Vector()
		: storage() {
	}


	// Copies the elements into memory of the same kind. A FromHeap vector copies with the allocator of the source. An External
	// vector has no memory of its own to copy into, so its copy is empty and not ready.
	Vector(const Vector& other)
		: storage(other.storage.CopyFor(other.size)) {
		CopyFrom(other);
	}


	// A move takes the storage and the elements with it; the source is left empty.
	Vector(Vector&& other) noexcept
		: storage(std::move(other.storage))
		, size(other.size) {
		other.size = 0;
	}


	// The arguments go to the storage, for example the allocator of Memory::FromHeap or the span of Memory::External.
	template <typename... Arguments>
		requires(
			sizeof...(Arguments) > 0
			&& std::constructible_from<Storage, Arguments...>)
	explicit Vector(Arguments&&... arguments)
		: storage(std::forward<Arguments>(arguments)...) {
	}


	~Vector() {
		DestroyElements();
	}


	// Copy assignment. Returns nothing, so a refused allocation is silent: use Assign for a checked copy.
	Vector& operator=(const Vector& other) {
		Assign(other);
		return *this;
	}


	Vector& operator=(Vector&& other) noexcept {
		if (this != &other) {
			DestroyElements();
			storage = std::move(other.storage);
			size = other.size;
			other.size = 0;
		}

		return *this;
	}


	// Copies other into this vector. Returns notReady when this vector has no memory, filled when it cannot hold that many
	// elements, and outOfMemory when the allocator refuses the growth. On a refusal the vector keeps its elements and capacity.
	ResultStatus Assign(const Vector& other) {
		if (this == &other) {
			return ResultStatus::ok;
		}

		if (other.size == 0) {
			DestroyElements();
			return ResultStatus::ok;
		}

		// A vector with no memory of its own takes the memory of the source, as the copy constructor does.
		if (!storage.Ready()) {
			storage = other.storage.CopyFor(other.size);
			if (!storage.Ready()) {
				return ResultStatus::notReady;
			}
		}

		ResultStatus status = Reserve(other.size);
		if (status != ResultStatus::ok) {
			return status;
		}

		DestroyElements();
		T* destination = storage.Data();
		const T* source = other.storage.Data();
		for (std::size_t index = 0; index < other.size; index++) {
			new (&destination[index]) T(source[index]);
		}
		size = other.size;
		return ResultStatus::ok;
	}


	// Whether the storage has its memory: always for Memory::Inside, once the allocator gave the block for Memory::FromHeap, and
	// when the span holds Capacity elements for Memory::External. A vector that is not ready holds no elements and refuses its
	// writes.
	bool Ready() const {
		return storage.Ready();
	}


	// Whether the storage can make memory of its own. False for Memory::Inside and Memory::External, and for a FromHeap vector
	// that was given no allocator.
	bool HasAllocator() const {
		return storage.HasAllocator();
	}


	// Appends one element. Returns filled when a fixed vector is full, notReady when the storage has no memory, and outOfMemory
	// when the allocator refuses the growth. When value lies in this vector's own buffer, it is copied before the buffer may move.
	ResultStatus PushBack(const T& value) {
		return PushBack(T(value));
	}


	ResultStatus PushBack(T&& value) {
		if (InOwnBuffer(&value)) {
			T copy(static_cast<T&&>(value));
			return PushBack(static_cast<T&&>(copy));
		}

		ResultStatus status = EnsureRoom(1);
		if (status != ResultStatus::ok) {
			return status;
		}

		T* data = storage.Data();
		new (&data[size]) T(static_cast<T&&>(value));
		size++;
		return ResultStatus::ok;
	}


	// Builds the element in the vector and returns it, or nullptr when the vector cannot hold one more. When the vector is full,
	// the element is built before the buffer is grown, because an argument may refer into the buffer that growing frees.
	template <typename... Arguments>
	T* EmplaceBack(Arguments&&... arguments) {
		if (size >= storage.Capacity() || !storage.Ready()) {
			T element(static_cast<Arguments&&>(arguments)...);
			if (PushBack(static_cast<T&&>(element)) != ResultStatus::ok) {
				return nullptr;
			}
			return storage.Data() + size - 1;
		}

		T* data = storage.Data();
		T* pointer = new (&data[size]) T(static_cast<Arguments&&>(arguments)...);
		size++;
		return pointer;
	}


	void PopBack() {
		if (size > 0) {
			size--;
			if constexpr (!std::is_trivially_destructible_v<T>) {
				storage.Data()[size].~T();
			}
		}
	}


	// Inserts value at index. Returns outOfRange for an index past the end, and the status of the growth otherwise.
	ResultStatus Insert(std::size_t index, const T& value) {
		if (index > size) {
			return ResultStatus::outOfRange;
		}

		T copy(value);
		ResultStatus status = EnsureRoom(1);
		if (status != ResultStatus::ok) {
			return status;
		}

		T* data = storage.Data();
		for (std::size_t position = size; position > index; position--) {
			new (&data[position]) T(static_cast<T&&>(data[position - 1]));
			data[position - 1].~T();
		}
		new (&data[index]) T(static_cast<T&&>(copy));
		size++;
		return ResultStatus::ok;
	}


	void Erase(std::size_t index) {
		if (index >= size) {
			return;
		}

		T* data = storage.Data();
		data[index].~T();
		for (std::size_t position = index; position + 1 < size; position++) {
			new (&data[position]) T(static_cast<T&&>(data[position + 1]));
			data[position + 1].~T();
		}
		size--;
	}


	void EraseRange(std::size_t first, std::size_t count) {
		if (first >= size || count == 0) {
			return;
		}
		if (first + count > size) {
			count = size - first;
		}

		T* data = storage.Data();
		for (std::size_t index = first; index < first + count; index++) {
			data[index].~T();
		}
		for (std::size_t index = first; index + count < size; index++) {
			new (&data[index]) T(static_cast<T&&>(data[index + count]));
			data[index + count].~T();
		}
		size -= count;
	}


	std::size_t Find(const T& value) const {
		const T* data = storage.Data();
		for (std::size_t index = 0; index < size; index++) {
			if (data[index] == value) {
				return index;
			}
		}
		return static_cast<std::size_t>(-1);
	}


	bool Contains(const T& value) const {
		return Find(value) != static_cast<std::size_t>(-1);
	}


	// The element at index. The index must be below Size(); a debug build asserts it. Use At() for a checked access.
	T& operator[](std::size_t index) {
		SystemAssert(index < size);
		return storage.Data()[index];
	}


	const T& operator[](std::size_t index) const {
		SystemAssert(index < size);
		return storage.Data()[index];
	}


	// The element at index, or nullptr when index is at or past the end. This is the checked form of operator[].
	T* At(std::size_t index) {
		if (index >= size) {
			return nullptr;
		}
		return storage.Data() + index;
	}


	const T* At(std::size_t index) const {
		if (index >= size) {
			return nullptr;
		}
		return storage.Data() + index;
	}


	// The first or last element, or nullptr when the vector is empty.
	T* Front() {
		if (size == 0) {
			return nullptr;
		}
		return storage.Data();
	}


	const T* Front() const {
		if (size == 0) {
			return nullptr;
		}
		return storage.Data();
	}


	T* Back() {
		if (size == 0) {
			return nullptr;
		}
		return storage.Data() + size - 1;
	}


	const T* Back() const {
		if (size == 0) {
			return nullptr;
		}
		return storage.Data() + size - 1;
	}


	T* Data() {
		return storage.Data();
	}


	const T* Data() const {
		return storage.Data();
	}


	std::size_t Size() const {
		return size;
	}


	std::size_t Capacity() const {
		return storage.Capacity();
	}


	bool Empty() const {
		return size == 0;
	}


	void Clear() {
		DestroyElements();
	}


	// Makes room for newCapacity elements. Returns filled when the vector cannot grow that far and outOfMemory when the allocator
	// refuses the block; on a refusal the elements and the capacity are unchanged.
	ResultStatus Reserve(std::size_t newCapacity) {
		if (!storage.Ready()) {
			return ResultStatus::notReady;
		}
		if (newCapacity <= storage.Capacity()) {
			return ResultStatus::ok;
		}
		if (newCapacity > kMaxCapacity) {
			return ResultStatus::outOfRange;
		}
		if constexpr (!Storage::Growth) {
			return ResultStatus::filled;
		}

		if (!storage.Reserve(newCapacity)) {
			return ResultStatus::outOfMemory;
		}
		return ResultStatus::ok;
	}


	// Grows or shrinks to newSize elements. A growth returns the status of Reserve; the elements are then default-constructed.
	ResultStatus Resize(std::size_t newSize) {
		if (newSize < size) {
			if constexpr (!std::is_trivially_destructible_v<T>) {
				T* data = storage.Data();
				for (std::size_t index = newSize; index < size; index++) {
					data[index].~T();
				}
			}
			size = newSize;
			return ResultStatus::ok;
		}

		if (newSize > size) {
			ResultStatus status = Reserve(newSize);
			if (status != ResultStatus::ok) {
				return status;
			}

			T* data = storage.Data();
			for (std::size_t index = size; index < newSize; index++) {
				new (&data[index]) T();
			}
			size = newSize;
		}
		return ResultStatus::ok;
	}


	Iterator begin() {
		return storage.Data();
	}


	Iterator end() {
		return size == 0 ? storage.Data() : storage.Data() + size;
	}


	ConstIterator begin() const {
		return storage.Data();
	}


	ConstIterator end() const {
		return size == 0 ? storage.Data() : storage.Data() + size;
	}

private:
	template <std::size_t OtherCapacity, typename OtherPolicy>
	friend class String;


	// String builds a copy of a text that lies in its own buffer with this: an empty vector built the same way as this one, with
	// room for wanted elements. Not ready when the storage has no way to make memory of its own.
	Vector Sibling(std::size_t wanted) const {
		Vector result;
		result.storage = storage.CopyFor(wanted);
		return result;
	}


	// Makes room for additional more elements, with the growth of the allocator form: four elements from empty, then double.
	ResultStatus EnsureRoom(std::size_t additional) {
		if (!storage.Ready()) {
			return ResultStatus::notReady;
		}
		if (size + additional <= storage.Capacity()) {
			return ResultStatus::ok;
		}
		if constexpr (!Storage::Growth) {
			return ResultStatus::filled;
		}

		std::size_t wanted = storage.Capacity() == 0
			? 4
			: (storage.Capacity() > kMaxCapacity / 2 ? kMaxCapacity : storage.Capacity() * 2);
		if (wanted < size + additional) {
			wanted = size + additional;
		}
		if (wanted > kMaxCapacity) {
			return ResultStatus::outOfRange;
		}

		if (!storage.Reserve(wanted)) {
			return ResultStatus::outOfMemory;
		}
		return ResultStatus::ok;
	}


	// Copies the elements of other, whose memory is the same kind. The copy constructor has already made room for size elements.
	void CopyFrom(const Vector& other) {
		if (other.size > storage.Capacity() || !storage.Ready()) {
			size = 0;
			return;
		}

		T* destination = storage.Data();
		const T* source = other.storage.Data();
		for (std::size_t index = 0; index < other.size; index++) {
			new (&destination[index]) T(source[index]);
		}
		size = other.size;
	}


	// True when pointer names an element slot of this vector's buffer, which a growth may free or move.
	bool InOwnBuffer(const T* pointer) const {
		if (!storage.Ready() || storage.Capacity() == 0) {
			return false;
		}

		std::uintptr_t address = reinterpret_cast<std::uintptr_t>(pointer);
		std::uintptr_t first = reinterpret_cast<std::uintptr_t>(storage.Data());
		return address >= first && address < first + storage.Capacity() * sizeof(T);
	}


	void DestroyElements() {
		if constexpr (!std::is_trivially_destructible_v<T>) {
			T* data = storage.Data();
			if (data != nullptr) {
				for (std::size_t index = 0; index < size; index++) {
					data[index].~T();
				}
			}
		}
		size = 0;
	}
};

}
