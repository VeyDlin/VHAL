# Callback

Namespace `Callback`, in `Common/Utilities/Callback/`. Three types hold a callable without allocating: `Callback::Delegate` stores a function with a context, `Callback::Ref` refers to one for the length of a call, and `Callback::Function` stores a small callable inline.

| Type | Holds | Size | Use |
|---|---|---|---|
| `Callback::Delegate<R(Args...)>` | a function pointer and a context pointer | 2 words | a callback stored in an object and called later |
| `Callback::Ref<R(Args...)>` | a reference to any callable, or a function pointer by value | 2 words | a callback given to a function that calls it before it returns |
| `Callback::Function<R(Args...)>` | the callable itself, inline, and an invoker | 3 words | a callback stored in an object and called later, with a small capture |

The library itself no longer uses `std::function`. See the last section.

## Delegate

```cpp
#include <Utilities/Callback/Delegate.h>

struct EventLog {
	void OnEvent(std::string_view type, std::string_view data, std::string_view id);
};

EventLog log;
Callback::Delegate<void(std::string_view, std::string_view, std::string_view)> onEvent;
onEvent = Callback::Delegate<void(std::string_view, std::string_view, std::string_view)>::Bind<EventLog, &EventLog::OnEvent>(&log);
```

Ways to make a Delegate:

- `Bind<&FreeFunction>()` for a free function with the signature of the Delegate.
- `Bind<T, &T::Method>(object)` for a member function, with a pointer to the object. A `const` member function takes a `const` object pointer.
- `BindMember<&T::Method>(object)` for a member function, with the signature taken from the member, so it is not written twice. It gives the same Delegate as `Bind`.
- `FromRaw(stub, context)` for a function that takes the context pointer as its first argument. The context is passed to the stub unchanged.

```cpp
auto onEvent = Callback::BindMember<&EventLog::OnEvent>(&log);
```

`BindMember` accepts `const` and `noexcept` members. An overloaded member name cannot be deduced: give the member's type with a cast, `BindMember<static_cast<void (EventLog::*)(std::string_view, std::string_view, std::string_view)>(&EventLog::OnEvent)>(&log)`.

A Delegate has no captures. A callback that needs state takes an object as its context. A lambda with captures does not fit.

A default-constructed Delegate is empty: `static_cast<bool>` gives `false`. `Reset()` empties a Delegate. Two Delegates are equal when they have the same target and stub.

The object or the context must outlive the Delegate.

## Ref

```cpp
#include <Utilities/Callback/Ref.h>

ResultStatus ReadBody(Callback::Ref<ResultStatus(std::span<const uint8>)> onBody);

ResultStatus ReadBodyTo(std::span<uint8> buffer, uint32& size) {
	size = 0;
	return ReadBody([&buffer, &size](std::span<const uint8> piece) -> ResultStatus {
		/* copy piece into buffer, count it in size */
		return ResultStatus::ok;
	});
}
```

A Ref accepts a lambda, a functor (by reference, `const` or not), a function pointer, and a function name. Each argument must be callable with the Ref's parameter types and return the Ref's result type. A mismatch fails to compile at the call site.

Rules:

- A Ref to a lambda or a functor is valid only for the call that receives it. Do not store it in a member, return it, or keep it past the full expression that built it. The compiler does not check this. The callable it refers to must still exist during the call.
- A Ref made from a function pointer or a function name holds the pointer itself, so it stays valid after the full expression that built it.
- A null function pointer makes an empty Ref, and `static_cast<bool>` gives `false`. A lambda or a functor is never empty. A function that takes a Ref and may receive an empty one checks it and returns an error.
- A Ref is two words and holds no allocation.
- A copy of a Ref refers to the same callable as the Ref it was copied from. It does not wrap the source Ref. A copy of a Ref to a lambda or a functor is valid only while that callable exists, as the Ref itself is.

## Function

```cpp
#include <Utilities/Callback/Function.h>

class Button {
public:
	Callback::Function<ResultStatus()> onPress;

	ResultStatus Press() {
		if (onPress) {
			return onPress();
		}
		return ResultStatus::ok;
	}
};

Button button;
int presses = 0;
button.onPress = [&presses]() -> ResultStatus {
	presses++;
	return ResultStatus::ok;
};
```

A Function stores its callable in the object. The callable lives inline, in `Capacity` bytes, and one invoker pointer calls it. The default capacity is two words. A Function never allocates and never throws. Its size is three words.

A Function stores:

- a captureless lambda, a function name or a function pointer;
- a lambda that captures pointers, references or plain values, when they fit in `Capacity`;
- `nullptr`, or nothing: an empty Function.

A Function is trivially copyable. A copy copies the bytes of the callable. A copy of a mutable lambda has its own state from the point of the copy, so the two count on their own afterwards.

The compiler refuses a callable in three cases. Each refusal is a `static_assert` with a message that says what to do:

- The callable is larger than `Capacity`. Capture a pointer to a struct, or give a larger `Capacity`. Holding a larger callable would need a heap allocation, and this type never allocates.
- The callable needs more alignment than a pointer. Capture a pointer to the object instead. The storage is aligned for a pointer only.
- The callable is not trivially copyable or not trivially destructible, as a lambda with a `std::string`, a `std::shared_ptr` or a `std::vector` capture is. A copy is a byte copy and the destructor never runs, so the object would be copied wrongly or never released. Capture pointers or references.

A call of an empty Function traps with `__builtin_trap()`. It stops the program at the call. It does not throw. Check the Function first with `if (callback)` when it may be empty.

Size, against `std::function`. On a 32-bit MCU a Function is 12 B: 8 B of storage and an invoker pointer. A `std::function` is 16 B there: 8 B of small buffer, a manager and an invoker. The manager is what a Function does not need. A `std::function` that is called empty throws `bad_function_call`, and that brings the throw and `abort` into the image.

## Choosing

- A callback that the function calls only before it returns (a parser's visitor, a body reader) takes a `Callback::Ref`.
- A callback that the object keeps and calls later, with state that fits in two words (an event handler, a button's press), is a `Callback::Function`.
- A callback that the object keeps and calls later, with an object as its context and no captures, is a `Callback::Delegate`.

## std::function

The adapters, `System` and the utilities hold their callbacks in `Callback::Function` (issue #129). Assigning a lambda, a function or `nullptr` to them works as it did with `std::function`. A lambda with a capture larger than two pointers, or with an owning capture, does not compile any more: capture a pointer to a struct instead.

An application can still use `std::function` in its own code. A callable whose capture is larger than the implementation's small buffer allocates through `operator new`, which is `malloc` on the device. A `std::function` object cannot be assigned to a library callback, because it is not trivially copyable. Assign the lambda itself.
