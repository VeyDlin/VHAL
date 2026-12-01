#pragma once
#include <Utilities/DataTypes.h>
#include <Utilities/Data/RegisterMap/RegisterMapList.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>


// The walk of a request over the entries of a bound map, in the positions of a protocol: a position is a byte or a register index, and an
// entry holds the positions from first up to end, exclusive. The walk knows no protocol. The protocol gives the entry at each cursor, the
// cursors being the order in which a request reaches the entries, and the walk checks and visits them.


// The entry at a cursor: its declaration index, the positions it holds, and whether a request may take a part of it. found is false when
// the cursor has no entry.
struct RegisterMapWalkSpan {
	bool found;
	std::size_t index;
	std::size_t first;
	std::size_t end;
	bool partial;
};


// Calls step(span, first, last) for each span from the cursor, in order, while position is below end. first and last are the positions of
// the request inside the span. A span must hold the position the walk is at, so a position with no entry, or a gap between two entries, is
// badAddress, and nothing after it is stepped. A step that does not return ok stops the walk with its status. The spans carry no entry, so
// a walk that only checks the spans never dispatches an entry.
template<typename Locate, typename Step>
ResultStatus RegisterMapWalkSpans(std::size_t cursor, std::size_t position, std::size_t end, Locate locate, Step step) {
	while (position < end) {
		RegisterMapWalkSpan span = locate(cursor);
		if (!span.found || span.first > position) {
			return ResultStatus::badAddress;
		}
		std::size_t last = span.end < end ? span.end : end;
		ResultStatus status = step(span, position, last);
		if (status != ResultStatus::ok) {
			return status;
		}
		position = last;
		cursor++;
	}
	return ResultStatus::ok;
}


// The action on the entry of the declaration index given, by a fold over the indexes. An index past the list is badAddress.
template<typename ListType, typename Action, std::size_t... Indexes>
ResultStatus RegisterMapWalkActAt(const ListType& list, std::size_t index, Action& action, std::index_sequence<Indexes...>) {
	ResultStatus status = ResultStatus::badAddress;
	((index == Indexes ? (status = action(RegisterMapNth<Indexes, ListType>::Of(list)), true) : false) || ...);
	return status;
}


// The walk of RegisterMapWalkSpans that also visits the entry of each span: visit(entry, first, last), with the entry of the span's index.
template<std::size_t Count, typename ListType, typename Locate, typename Visit>
ResultStatus RegisterMapWalkSteps(const ListType& list, std::size_t cursor, std::size_t position, std::size_t end, Locate locate, Visit visit) {
	return RegisterMapWalkSpans(cursor, position, end, locate, [&](const RegisterMapWalkSpan& span, std::size_t first, std::size_t last) {
		auto act = [&](const auto& entry) {
			return visit(entry, first, last);
		};
		return RegisterMapWalkActAt(list, span.index, act, std::make_index_sequence<Count>{});
	});
}
