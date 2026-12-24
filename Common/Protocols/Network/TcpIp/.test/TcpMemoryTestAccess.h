#pragma once
// The test's view of the memory of the TCP slots of an interface built with TcpBuffersFromAllocator. The interface declares this struct a friend, so
// a test reads its table without a public call of the stack. A slot is busy when it is not free, and it holds blocks when the table gave it two.
// Between two calls of the stack, a free slot holds none (ReturnFreeTcpBlocks), and every busy slot holds its two blocks.
#include <cstddef>


namespace TcpIp {


struct TcpMemoryTestAccess {
	// The TIME-WAIT entries of the stack, for a test that aims segments at them. Only a stack with TcpTimeWait() has them.
	template <typename StackType>
	static const auto& TimeWaitEntries(const StackType& stack) {
		return stack.tcp.timeWait.entries;
	}


	// The number of busy slots, the slots that hold blocks, and the free slots that still hold blocks.
	template <typename StackType>
	static void Count(const StackType& stack, std::size_t& busy, std::size_t& holding, std::size_t& freeHolding) {
		busy = 0U;
		holding = 0U;
		freeHolding = 0U;
		for (std::size_t index = 0U; index < stack.tcp.slots.size(); index++) {
			bool held = stack.tcp.Holds(index);
			if (stack.tcp.IsFree(index)) {
				if (held) {
					freeHolding++;
				}
			} else {
				busy++;
			}

			if (held) {
				holding++;
			}
		}
	}


	// The number of busy slots in any build: a slot is busy when it is not free. Unlike the counts above, it also sees a slot that was never claimed.
	template <typename StackType>
	static std::size_t BusyCount(const StackType& stack) {
		std::size_t busy = 0U;
		for (std::size_t index = 0U; index < stack.tcp.slots.size(); index++) {
			if (!stack.tcp.IsFree(index)) {
				busy++;
			}
		}

		return busy;
	}


	// The free slots whose send ring still has a size. A returned slot's rings are bound to empty spans (TcpConnectionTable.h), so no free slot has one.
	template <typename StackType>
	static std::size_t FreeSlotsWithRings(const StackType& stack) {
		std::size_t count = 0U;
		for (std::size_t index = 0U; index < stack.tcp.slots.size(); index++) {
			if (stack.tcp.IsFree(index) && stack.tcp.slots[index].connection.SendCapacity() != 0U) {
				count++;
			}
		}

		return count;
	}
};


}
