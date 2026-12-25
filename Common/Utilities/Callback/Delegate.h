#pragma once

#include <cstddef>

namespace Callback {

// A stored callable: a function pointer with an optional context object. It never allocates and holds no captures.
template<typename Sig>
class Delegate;

template<typename Ret, typename... Args>
class Delegate<Ret(Args...)> {
private:
	using StubFn = Ret(*)(void*, Args...);

	void* object = nullptr;
	StubFn stub = nullptr;

public:
	Delegate() = default;


	template<Ret(*FreeFunc)(Args...)>
	static Delegate Bind() {
		Delegate d;
		d.object = nullptr;
		d.stub = [](void*, Args... args) -> Ret {
			return FreeFunc(static_cast<Args&&>(args)...);
		};
		return d;
	}


	template<typename T, Ret(T::*Method)(Args...)>
	static Delegate Bind(T* obj) {
		Delegate d;
		d.object = obj;
		d.stub = [](void* o, Args... args) -> Ret {
			return (static_cast<T*>(o)->*Method)(static_cast<Args&&>(args)...);
		};
		return d;
	}


	template<typename T, Ret(T::*Method)(Args...) const>
	static Delegate Bind(const T* obj) {
		Delegate d;
		d.object = const_cast<void*>(static_cast<const void*>(obj));
		d.stub = [](void* o, Args... args) -> Ret {
			return (static_cast<const T*>(o)->*Method)(static_cast<Args&&>(args)...);
		};
		return d;
	}


	static Delegate FromRaw(StubFn fn, void* context = nullptr) {
		Delegate d;
		d.object = context;
		d.stub = fn;
		return d;
	}


	Ret operator()(Args... args) const {
		return stub(object, static_cast<Args&&>(args)...);
	}


	explicit operator bool() const {
		return stub != nullptr;
	}


	void Reset() {
		object = nullptr;
		stub = nullptr;
	}


	bool operator==(const Delegate& other) const {
		return object == other.object && stub == other.stub;
	}


	bool operator!=(const Delegate& other) const {
		return !(*this == other);
	}
};


// The class and the signature of a pointer to a non-static member function, for BindMember. Every other argument has no
// entry, so it is refused.
template<typename Method>
struct MemberFunctionTraits {
	static_assert(sizeof(Method) == 0, "BindMember takes a pointer to a non-static member function (&Class::Method)");
};


template<typename Class, typename Ret, typename... Args>
struct MemberFunctionTraits<Ret (Class::*)(Args...)> {
	using ClassType = Class;
	using Signature = Ret(Args...);
};


template<typename Class, typename Ret, typename... Args>
struct MemberFunctionTraits<Ret (Class::*)(Args...) const> {
	using ClassType = Class;
	using Signature = Ret(Args...);
};


template<typename Class, typename Ret, typename... Args>
struct MemberFunctionTraits<Ret (Class::*)(Args...) noexcept> {
	using ClassType = Class;
	using Signature = Ret(Args...);
};


template<typename Class, typename Ret, typename... Args>
struct MemberFunctionTraits<Ret (Class::*)(Args...) const noexcept> {
	using ClassType = Class;
	using Signature = Ret(Args...);
};


// The delegate of a member function, with the signature taken from the member: BindMember<&EventLog::OnEvent>(&log). It is the
// same delegate as Delegate::Bind<EventLog, &EventLog::OnEvent>(&log). An overloaded name cannot be deduced; give the member's
// type with a cast, as in BindMember<static_cast<void (EventLog::*)(int)>(&EventLog::OnEvent)>(&log).
template<auto Method, typename Object>
Delegate<typename MemberFunctionTraits<decltype(Method)>::Signature> BindMember(Object* object) {
	using Traits = MemberFunctionTraits<decltype(Method)>;
	return Delegate<typename Traits::Signature>::template Bind<typename Traits::ClassType, Method>(object);
}

}
