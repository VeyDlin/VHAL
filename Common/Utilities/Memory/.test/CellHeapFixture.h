#pragma once

// The manager and the policies that the ManagedHeap host tests share. CellManager is a manager over 32 cells of 32 bytes in a static
// buffer. A block is a run of whole cells, and every block starts at a cell, so it is aligned to 32. The lock and the out-of-memory
// policy record what they see, and each test starts from zero counts with ResetTracking().

#include <Utilities/Memory/ManagedHeap.h>

#include <cstddef>
#include <cstdint>


// Counts the calls of the lock. A call that finds the lock already held is nested.
struct TrackingLock {
	static inline bool held = false;
	static inline int lockCount = 0;
	static inline int unlockCount = 0;
	static inline int nestedCount = 0;


	static void Lock() {
		if (held) {
			nestedCount++;
		}
		held = true;
		lockCount++;
	}


	static void Unlock() {
		held = false;
		unlockCount++;
	}


	static void Reset() {
		held = false;
		lockCount = 0;
		unlockCount = 0;
		nestedCount = 0;
	}
};


// Counts the notifications, and records whether the lock was held when one came.
struct CountingOom {
	static inline std::size_t notifyCount = 0;
	static inline bool heldAtNotify = false;


	static void Notify() {
		notifyCount++;
		heldAtNotify = TrackingLock::held;
	}


	static void Reset() {
		notifyCount = 0;
		heldAtNotify = false;
	}
};


// Cells of the static buffer. The constructor frees every cell, so a manager built for a test starts with the buffer empty. The
// counts are of this manager object; the cells are shared by every object of the class, so one manager is used at a time.
class CellManager {
public:
	static constexpr std::size_t CellCount = 32;
	static constexpr std::size_t CellSize = 32;

	std::size_t takeCount = 0;
	std::size_t giveCount = 0;
	std::size_t lastTakeSize = 0;
	std::size_t lastTakeAlignment = 0;
	std::size_t lastGiveSize = 0;
	void* lastGiveData = nullptr;
	std::size_t callsWithLock = 0;
	std::size_t callsWithoutLock = 0;
	std::size_t foreignGives = 0;
	bool refuse = false;


private:
	alignas(CellSize) static inline std::uint8_t buffer[CellCount * CellSize] = {};
	static inline bool used[CellCount] = {};


public:
	CellManager() {
		for (std::size_t cell = 0; cell < CellCount; cell++) {
			used[cell] = false;
		}
	}


	void* Take(std::size_t size, std::size_t alignment) {
		takeCount++;
		lastTakeSize = size;
		lastTakeAlignment = alignment;
		RecordLock();

		if (refuse || size > CellCount * CellSize || alignment > CellSize) {
			return nullptr;
		}

		std::size_t cells = (size + CellSize - 1) / CellSize;
		std::size_t run = 0;
		for (std::size_t cell = 0; cell < CellCount; cell++) {
			run = used[cell] ? 0 : run + 1;
			if (run == cells) {
				std::size_t first = cell + 1 - cells;
				for (std::size_t mark = first; mark <= cell; mark++) {
					used[mark] = true;
				}
				return buffer + first * CellSize;
			}
		}
		return nullptr;
	}


	void Give(void* data, std::size_t size) {
		giveCount++;
		lastGiveSize = size;
		lastGiveData = data;
		RecordLock();

		if (!Owns(data)) {
			foreignGives++;
			return;
		}

		std::size_t first = static_cast<std::size_t>(static_cast<std::uint8_t*>(data) - buffer) / CellSize;
		std::size_t cells = (size + CellSize - 1) / CellSize;
		for (std::size_t mark = first; mark < first + cells; mark++) {
			used[mark] = false;
		}
	}


	static std::size_t BusyCells() {
		std::size_t busy = 0;
		for (std::size_t cell = 0; cell < CellCount; cell++) {
			if (used[cell]) {
				busy++;
			}
		}
		return busy;
	}


private:
	void RecordLock() {
		if (TrackingLock::held) {
			callsWithLock++;
		} else {
			callsWithoutLock++;
		}
	}


	static bool Owns(const void* data) {
		std::uintptr_t start = reinterpret_cast<std::uintptr_t>(buffer);
		std::uintptr_t address = reinterpret_cast<std::uintptr_t>(data);
		return address >= start && address - start < sizeof(buffer);
	}
};


using TestHeap = Memory::ManagedHeap<CellManager, 16, TrackingLock, CountingOom>;
using SmallHeap = Memory::ManagedHeap<CellManager, 2, TrackingLock, CountingOom>;


inline void ResetTracking() {
	TrackingLock::Reset();
	CountingOom::Reset();
}
