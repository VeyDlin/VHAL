#pragma once

#include <cstddef>
#include <new>
#include <type_traits>
#include <utility>

namespace Callback {

// An owning callable: the stored callable lives inline, in Capacity bytes, and one invoker pointer calls it. It never allocates,
// never throws, and has no manager, so a Function is trivially copyable and a copy of it is a byte copy. A copy of a mutable lambda
// has its own state from the point of the copy. The stored callable must be trivially copyable and trivially destructible: capture
// pointers or references, not objects that own resources. A call of an empty Function traps.
template<typename Signature, std::size_t Capacity = 2 * sizeof(void*)>
class Function;

template<typename Result, typename... Arguments, std::size_t Capacity>
class Function<Result(Arguments...), Capacity> {
public:
	using Invoker = Result (*)(std::byte*, Arguments...);


private:
	alignas(void*) mutable std::byte storage[Capacity]{};
	Invoker invoke = nullptr;


public:
	Function() = default;


	// nullptr makes an empty Function, as it does for std::function.
	Function(std::nullptr_t) {
	}


	// Any callable that is not a Function and that can be called with the Function's arguments and returns the Function's result.
	// A function pointer that is null makes an empty Function. A function name decays to a pointer.
	template<typename Callable>
		requires(!std::is_same_v<Callable, Function>
			&& std::is_invocable_r_v<Result, Callable&, Arguments...>)
	Function(Callable callable) {
		Store(callable);
	}


	Function& operator=(std::nullptr_t) {
		invoke = nullptr;
		return *this;
	}


	template<typename Callable>
		requires(!std::is_same_v<Callable, Function>
			&& std::is_invocable_r_v<Result, Callable&, Arguments...>)
	Function& operator=(Callable callable) {
		Store(callable);
		return *this;
	}


	explicit operator bool() const {
		return invoke != nullptr;
	}


	friend bool operator==(const Function& function, std::nullptr_t) {
		return function.invoke == nullptr;
	}


	Result operator()(Arguments... arguments) const {
		if (invoke == nullptr) {
			__builtin_trap();
		}
		return invoke(storage, std::forward<Arguments>(arguments)...);
	}


private:
	template<typename Callable>
	void Store(const Callable& callable) {
		if constexpr (std::is_pointer_v<Callable>) {
			if (callable == nullptr) {
				invoke = nullptr;
				return;
			}
		}

		static_assert(sizeof(Callable) <= Capacity,
			"the callable is larger than the Function's capacity: capture a pointer to a struct, or give a larger Capacity");
		static_assert(alignof(Callable) <= alignof(void*),
			"the callable needs more alignment than a pointer: capture a pointer to the over-aligned object instead");
		static_assert(std::is_trivially_copyable_v<Callable> && std::is_trivially_destructible_v<Callable>,
			"capture pointers or references, not objects that own resources");

		::new (static_cast<void*>(storage)) Callable(callable);
		invoke = &Invoke<Callable>;
	}


	template<typename Callable>
	static Result Invoke(std::byte* stored, Arguments... arguments) {
		Callable* object = std::launder(reinterpret_cast<Callable*>(stored));
		if constexpr (std::is_void_v<Result>) {
			(*object)(std::forward<Arguments>(arguments)...);
		} else {
			return (*object)(std::forward<Arguments>(arguments)...);
		}
	}
};

}
