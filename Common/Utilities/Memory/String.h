#pragma once

#include <System/System.h>
#include <Utilities/Memory/Vector.h>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>
#include <utility>

namespace Memory {

// A string of up to Capacity characters plus its terminator, in the storage the last template argument names:
//
//     String<16>                       Memory::Inside, the default: the text is a member array
//     String<16, Memory::FromHeap<>>   a block from an allocator; the block may grow past Capacity
//     String<16, Memory::External>     the caller's span, which holds Capacity + 1 characters
//
// The policy and the capacity follow Vector, which keeps the text; see Vector.h. Capacity is the initial capacity for FromHeap and
// the whole capacity for Inside and External.
//
// A write on a fixed string that is full returns filled; a write on a storage that is not ready returns notReady; a refused
// allocator returns outOfMemory. Neither crashes, and the text is unchanged. Constructors and operator+ cannot return a status:
// they yield an empty string on failure, so use the checked member functions where the difference matters.
template <std::size_t Capacity, typename Policy = Inside>
class String {
public:
	static constexpr std::size_t Npos = static_cast<std::size_t>(-1);

private:
	using Text = Vector<char, Capacity + 1, Policy>;

	Text data;

public:
	constexpr String() = default;


	String(const char* text) {
		SetText(text);
	}


	// The arguments go to the storage, for example the allocator of Memory::FromHeap or the span of Memory::External.
	template <typename... Arguments>
		requires(
			sizeof...(Arguments) > 0
			&& std::constructible_from<Text, Arguments...>)
	explicit String(Arguments&&... arguments)
		: data(std::forward<Arguments>(arguments)...) {
	}


	template <typename... Arguments>
		requires std::constructible_from<Text, Arguments...>
	String(const char* text, Arguments&&... arguments)
		: data(std::forward<Arguments>(arguments)...) {
		SetText(text);
	}


	String(const String&) = default;
	String(String&&) noexcept = default;


	// Cannot report failure: use Assign for a checked copy. On failure the old text is kept.
	String& operator=(const String& other) {
		Assign(other);
		return *this;
	}


	String& operator=(String&& other) noexcept = default;


	// Copies other into this string. Returns notReady when this string has no memory, filled when it cannot hold that many
	// characters, and outOfMemory when the allocator refuses the growth. On a refusal the text is unchanged.
	ResultStatus Assign(const String& other) {
		return data.Assign(other.data);
	}


	// Whether the storage has its memory: always for Memory::Inside, once the allocator gave the block for Memory::FromHeap, and
	// when the span holds Capacity + 1 characters for Memory::External.
	bool Ready() const {
		return data.Ready();
	}


	std::size_t Length() const {
		if (data.Empty()) {
			return 0;
		}
		return data.Size() - 1;
	}


	bool Empty() const {
		return Length() == 0;
	}


	// The text, terminated. An empty string has no buffer, and this returns "".
	const char* Data() const {
		if (data.Empty()) {
			return "";
		}
		return data.Data();
	}


	// The character at index, which must be below Length(). A debug build asserts it. Use At() for a checked access.
	char& operator[](std::size_t index) {
		SystemAssert(index < Length());
		return data[index];
	}


	const char& operator[](std::size_t index) const {
		SystemAssert(index < Length());
		return data[index];
	}


	// The character at index, or nullptr when index is at or past the end.
	char* At(std::size_t index) {
		if (index >= Length()) {
			return nullptr;
		}
		return data.Data() + index;
	}


	const char* At(std::size_t index) const {
		if (index >= Length()) {
			return nullptr;
		}
		return data.Data() + index;
	}


	// Appends a text. Returns filled when a fixed string is full, notReady when the storage has no memory, and outOfMemory when
	// the allocator refuses the growth. A text that lies in this string's own buffer is copied before the buffer may move.
	ResultStatus Append(const char* text) {
		if (text == nullptr) {
			return ResultStatus::ok;
		}

		std::size_t length = strlen(text);
		if (length == 0) {
			return ResultStatus::ok;
		}

		std::size_t offset = 0;
		bool inside = IsInOwnBuffer(text, offset);
		ResultStatus status = ReserveFor(Length() + length);
		if (status != ResultStatus::ok) {
			return status;
		}
		if (inside) {
			// The block may have moved, and the text keeps its offset in it.
			text = Data() + offset;
		}

		PopTerminator();
		for (std::size_t index = 0; index < length; index++) {
			if (data.PushBack(text[index]) != ResultStatus::ok) {
				return ResultStatus::outOfMemory;
			}
		}
		if (data.PushBack('\0') != ResultStatus::ok) {
			return ResultStatus::outOfMemory;
		}
		return ResultStatus::ok;
	}


	ResultStatus Append(char character) {
		ResultStatus status = ReserveFor(Length() + 1);
		if (status != ResultStatus::ok) {
			return status;
		}

		PopTerminator();
		if (data.PushBack(character) != ResultStatus::ok) {
			return ResultStatus::outOfMemory;
		}
		if (data.PushBack('\0') != ResultStatus::ok) {
			return ResultStatus::outOfMemory;
		}
		return ResultStatus::ok;
	}


	ResultStatus Append(const String& other) {
		return Append(other.Data());
	}


	void Clear() {
		data.Clear();
	}


	// Inserts a text at index. Returns outOfRange for an index past the end, and the status of the growth otherwise.
	ResultStatus Insert(std::size_t index, const char* text) {
		if (text == nullptr) {
			return ResultStatus::ok;
		}

		std::size_t insertLength = strlen(text);
		if (insertLength == 0) {
			return ResultStatus::ok;
		}

		std::size_t length = Length();
		if (index > length) {
			return ResultStatus::outOfRange;
		}

		// A text inside this string's own buffer lies in the region that the insertion rewrites, so it is copied first. The copy
		// takes its memory the same way the string does; an External string has no memory of its own to copy into. The copy stays
		// alive until the inserted characters are read.
		std::size_t offset = 0;
		if (IsInOwnBuffer(text, offset)) {
			Text copy = data.Sibling(insertLength + 1);
			if (!copy.Ready()) {
				return data.HasAllocator() ? ResultStatus::outOfMemory : ResultStatus::notReady;
			}
			if (copy.Capacity() < insertLength + 1) {
				return ResultStatus::filled;
			}

			for (std::size_t position = 0; position < insertLength; position++) {
				if (copy.PushBack(text[position]) != ResultStatus::ok) {
					return ResultStatus::outOfMemory;
				}
			}
			if (copy.PushBack('\0') != ResultStatus::ok) {
				return ResultStatus::outOfMemory;
			}
			return InsertText(index, copy.Data(), insertLength);
		}

		return InsertText(index, text, insertLength);
	}


	ResultStatus Insert(std::size_t index, char character) {
		std::size_t length = Length();
		if (index > length) {
			return ResultStatus::outOfRange;
		}

		ResultStatus status = ReserveFor(length + 1);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = EnsureTerminator();
		if (status != ResultStatus::ok) {
			return status;
		}

		return data.Insert(index, character);
	}


	void Erase(std::size_t index, std::size_t count = 1) {
		std::size_t length = Length();
		if (index >= length || count == 0) {
			return;
		}
		if (count > length - index) {
			count = length - index;
		}
		data.EraseRange(index, count);
	}


	std::size_t Find(char character, std::size_t from = 0) const {
		std::size_t length = Length();
		const char* text = Data();
		for (std::size_t index = from; index < length; index++) {
			if (text[index] == character) {
				return index;
			}
		}
		return Npos;
	}


	std::size_t Find(const char* text, std::size_t from = 0) const {
		if (text == nullptr) {
			return Npos;
		}

		std::size_t subLength = strlen(text);
		if (subLength == 0) {
			return from;
		}

		std::size_t length = Length();
		if (subLength > length) {
			return Npos;
		}

		const char* source = Data();
		for (std::size_t index = from; index + subLength <= length; index++) {
			if (memcmp(source + index, text, subLength) == 0) {
				return index;
			}
		}
		return Npos;
	}


	bool Contains(char character) const {
		return Find(character) != Npos;
	}


	bool Contains(const char* text) const {
		return Find(text) != Npos;
	}


	bool StartsWith(const char* prefix) const {
		if (prefix == nullptr) {
			return true;
		}

		std::size_t prefixLength = strlen(prefix);
		if (prefixLength > Length()) {
			return false;
		}
		return memcmp(Data(), prefix, prefixLength) == 0;
	}


	bool EndsWith(const char* suffix) const {
		if (suffix == nullptr) {
			return true;
		}

		std::size_t suffixLength = strlen(suffix);
		std::size_t length = Length();
		if (suffixLength > length) {
			return false;
		}
		return memcmp(Data() + length - suffixLength, suffix, suffixLength) == 0;
	}


	// Stores the substring into out and returns ok, or the status of the memory it needs. An output string with an allocator of its
	// own takes the memory from it; another takes it from this string's storage. On a refusal out is unchanged. An External string
	// cannot make the separate memory a substring needs, so Substr refuses a non-empty substring for it.
	ResultStatus Substr(std::size_t position, String& out, std::size_t count = Npos) const {
		std::size_t length = Length();
		if (position >= length) {
			out.Clear();
			return ResultStatus::ok;
		}
		if (count == Npos || count > length - position) {
			count = length - position;
		}
		if (count == 0) {
			out.Clear();
			return ResultStatus::ok;
		}

		// The output string's allocator serves when it has one, even if it refuses; the source's serves otherwise.
		Text result;
		if (out.data.HasAllocator()) {
			result = out.data.Sibling(count + 1);
			if (!result.Ready()) {
				return ResultStatus::outOfMemory;
			}
		} else {
			result = data.Sibling(count + 1);
			if (!result.Ready()) {
				return ResultStatus::notReady;
			}
		}
		if (result.Capacity() < count + 1) {
			return ResultStatus::filled;
		}

		const char* source = Data();
		for (std::size_t index = 0; index < count; index++) {
			if (result.PushBack(source[position + index]) != ResultStatus::ok) {
				return ResultStatus::outOfMemory;
			}
		}
		if (result.PushBack('\0') != ResultStatus::ok) {
			return ResultStatus::outOfMemory;
		}

		out.data = static_cast<Text&&>(result);
		return ResultStatus::ok;
	}


	std::string_view ToView() const {
		return std::string_view(Data(), Length());
	}


	bool operator==(const String& other) const {
		if (Length() != other.Length()) {
			return false;
		}
		return memcmp(Data(), other.Data(), Length()) == 0;
	}


	bool operator!=(const String& other) const {
		return !(*this == other);
	}


	bool operator==(const char* text) const {
		if (text == nullptr) {
			return Empty();
		}
		return strcmp(Data(), text) == 0;
	}


	bool operator!=(const char* text) const {
		return !(*this == text);
	}


	// Returns an empty string when the allocator refuses memory or a fixed string cannot hold the result; use Append for a checked
	// concatenation.
	String operator+(const String& other) const {
		String result(*this);
		if (result.Length() != Length() || result.Append(other) != ResultStatus::ok) {
			return String();
		}
		return result;
	}


	String operator+(const char* text) const {
		String result(*this);
		if (result.Length() != Length() || result.Append(text) != ResultStatus::ok) {
			return String();
		}
		return result;
	}

private:
	// True when text lies in this string's own text, and then offset is its distance from the first character.
	bool IsInOwnBuffer(const char* text, std::size_t& offset) const {
		if (data.Empty()) {
			return false;
		}

		std::uintptr_t begin = reinterpret_cast<std::uintptr_t>(data.Data());
		std::uintptr_t address = reinterpret_cast<std::uintptr_t>(text);
		if (address < begin || address >= begin + data.Size()) {
			return false;
		}

		offset = static_cast<std::size_t>(address - begin);
		return true;
	}


	// Inserts insertLength characters of text, which must not lie in this string's own buffer.
	ResultStatus InsertText(std::size_t index, const char* text, std::size_t insertLength) {
		ResultStatus status = ReserveFor(Length() + insertLength);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = EnsureTerminator();
		if (status != ResultStatus::ok) {
			return status;
		}

		for (std::size_t position = 0; position < insertLength; position++) {
			if (data.Insert(index + position, text[position]) != ResultStatus::ok) {
				return ResultStatus::outOfMemory;
			}
		}
		return ResultStatus::ok;
	}


	// Capacity for contentLength characters plus the terminator.
	ResultStatus ReserveFor(std::size_t contentLength) {
		return data.Reserve(contentLength + 1);
	}


	// Only called with capacity already reserved, so this cannot allocate.
	void PopTerminator() {
		char* last = data.Back();
		if (last != nullptr && *last == '\0') {
			data.PopBack();
		}
	}


	ResultStatus EnsureTerminator() {
		if (data.Empty()) {
			return data.PushBack('\0');
		}
		return ResultStatus::ok;
	}


	// Used by the constructors on a string that is still empty: a refused allocation leaves it empty.
	ResultStatus SetText(const char* text) {
		if (text == nullptr) {
			return ResultStatus::ok;
		}

		std::size_t length = strlen(text);
		ResultStatus status = ReserveFor(length);
		if (status != ResultStatus::ok) {
			return status;
		}

		for (std::size_t index = 0; index < length; index++) {
			if (data.PushBack(text[index]) != ResultStatus::ok) {
				return ResultStatus::outOfMemory;
			}
		}
		if (data.PushBack('\0') != ResultStatus::ok) {
			return ResultStatus::outOfMemory;
		}
		return ResultStatus::ok;
	}
};

}
