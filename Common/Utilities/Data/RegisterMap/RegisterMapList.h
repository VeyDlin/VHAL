#pragma once
#include <cstddef>
#include <type_traits>
#include <utility>


// The entries of a description as a list of values of different types, one member per entry. A std::tuple inside a constant made
// through a function pointer does not compile with the current GCC, and this list does. The list is flat: each entry is a base of the
// list, indexed by its position, so an access, a copy and a visit take a constant depth of calls, whatever the number of entries.
// The entries are the parameter pack of the list, so a list of N entries has the type RegisterMapList<E0, ..., EN-1>.


template<std::size_t Index, typename Entry>
struct RegisterMapLeaf {
	Entry value;
};


template<typename Indexes, typename... Entries>
struct RegisterMapStorage;


template<std::size_t... Indexes, typename... Entries>
struct RegisterMapStorage<std::index_sequence<Indexes...>, Entries...> : RegisterMapLeaf<Indexes, Entries>... {
};


template<typename... Entries>
struct RegisterMapList : RegisterMapStorage<std::make_index_sequence<sizeof...(Entries)>, Entries...> {
};


// The value of the leaf at Index. The entry type is deduced from the list's base for that index.
template<std::size_t Index, typename Entry>
constexpr const Entry& RegisterMapLeafOf(const RegisterMapLeaf<Index, Entry>& leaf) {
	return leaf.value;
}


template<std::size_t Index, typename Entry>
Entry RegisterMapLeafType(const RegisterMapLeaf<Index, Entry>&);


// The type and the access of element Index of a list.
template<std::size_t Index, typename List>
struct RegisterMapNth;


template<std::size_t Index, typename... Entries>
struct RegisterMapNth<Index, RegisterMapList<Entries...>> {
	using type = decltype(RegisterMapLeafType<Index>(std::declval<const RegisterMapList<Entries...>&>()));


	static constexpr const type& Of(const RegisterMapList<Entries...>& list) {
		return RegisterMapLeafOf<Index>(list);
	}
};


// A list of the values given, in order, built from one expansion over the index sequence.
template<std::size_t... Indexes, typename... Entries>
constexpr RegisterMapList<Entries...> RegisterMapListFrom(std::index_sequence<Indexes...>, const Entries&... values) {
	return RegisterMapList<Entries...>{ { RegisterMapLeaf<Indexes, Entries>{ values }... } };
}


template<typename... Entries>
constexpr RegisterMapList<Entries...> RegisterMapListOf(const Entries&... values) {
	return RegisterMapListFrom(std::make_index_sequence<sizeof...(Entries)>{}, values...);
}


// The list with entry added at the end. The elements of the list given are copied, one leaf each.
template<typename Entry, typename... Entries, std::size_t... Indexes>
constexpr RegisterMapList<Entries..., Entry> RegisterMapListAppendAt(const RegisterMapList<Entries...>& list, const Entry& entry, std::index_sequence<Indexes...>) {
	return RegisterMapList<Entries..., Entry>{ { RegisterMapLeaf<Indexes, Entries>{ RegisterMapLeafOf<Indexes>(list) }..., RegisterMapLeaf<sizeof...(Entries), Entry>{ entry } } };
}


template<typename Entry, typename... Entries>
constexpr RegisterMapList<Entries..., Entry> RegisterMapListAppend(const RegisterMapList<Entries...>& list, const Entry& entry) {
	return RegisterMapListAppendAt(list, entry, std::make_index_sequence<sizeof...(Entries)>{});
}


// The element kept, or the value given for the last element. The value is only read where its type is the element's.
template<typename Entry, typename Last>
constexpr Entry RegisterMapListPick(const Entry& kept, const Last&, std::false_type) {
	return kept;
}


template<typename Entry, typename Last>
constexpr Entry RegisterMapListPick(const Entry&, const Last& value, std::true_type) {
	return value;
}


// The list with its last element replaced. The list keeps its type, so a step on an entry does not change the chain's type.
template<typename Last, typename... Entries, std::size_t... Indexes>
constexpr RegisterMapList<Entries...> RegisterMapListReplaceLastAt(const RegisterMapList<Entries...>& list, const Last& value, std::index_sequence<Indexes...>) {
	return RegisterMapList<Entries...>{ { RegisterMapLeaf<Indexes, Entries>{ RegisterMapListPick(RegisterMapLeafOf<Indexes>(list), value, std::bool_constant<Indexes + 1 == sizeof...(Entries)>{}) }... } };
}


template<typename Last, typename... Entries>
constexpr RegisterMapList<Entries...> RegisterMapListReplaceLast(const RegisterMapList<Entries...>& list, const Last& value) {
	static_assert(sizeof...(Entries) >= 1, "RegisterMapListReplaceLast: the list has no last element");
	return RegisterMapListReplaceLastAt(list, value, std::make_index_sequence<sizeof...(Entries)>{});
}


// The indexes 0 to Size - 1 in ascending order of keyOf(index), by an insertion sort. Equal keys keep the order of their indexes.
template<typename IndexType, std::size_t Size, typename KeyOf>
constexpr std::array<IndexType, Size> RegisterMapSortedOrder(KeyOf keyOf) {
	std::array<IndexType, Size> order{};
	for (std::size_t index = 0; index < Size; index++) {
		order[index] = static_cast<IndexType>(index);
	}
	for (std::size_t index = 1; index < Size; index++) {
		std::size_t position = index;
		while (position > 0 && keyOf(order[position - 1]) > keyOf(order[position])) {
			IndexType held = order[position - 1];
			order[position - 1] = order[position];
			order[position] = held;
			position--;
		}
	}
	return order;
}


// The result of the action for the element at index, or fallback when the list has no such element. Only the element's own action is
// called; the other elements are not visited. The check is one fold over the indexes, so no call nests in another.
template<typename Result, typename Action, typename... Entries, std::size_t... Indexes>
constexpr Result RegisterMapListVisitAt(const RegisterMapList<Entries...>& list, std::size_t index, Action action, Result fallback, std::index_sequence<Indexes...>) {
	Result result = fallback;
	static_cast<void>(((index == Indexes ? (result = action(RegisterMapLeafOf<Indexes>(list)), true) : false) || ...));
	return result;
}


template<typename Result, typename Action, typename... Entries>
constexpr Result RegisterMapListVisit(const RegisterMapList<Entries...>& list, std::size_t index, Action action, Result fallback) {
	return RegisterMapListVisitAt<Result>(list, index, action, fallback, std::make_index_sequence<sizeof...(Entries)>{});
}
