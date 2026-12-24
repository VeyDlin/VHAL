#pragma once

// The manager and the policies that the ManagedHeap host tests share. RecordingCellManager wraps CellHeapManager<>, a manager over 32
// cells of 32 bytes, and records the calls of the heap: how many, with which sizes and alignments, and whether the lock was held. A
// test can make it refuse every request. The lock and the out-of-memory policy record what they see, and each test starts from zero
// counts with ResetTracking().

#include <Utilities/Memory/ManagedHeap.h>
#include "CellHeapManager.h"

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


// A CellHeapManager<> that counts its calls. Each object has its own cells, so a test starts with every cell free.
class RecordingCellManager {
public:
	std::size_t takeCount = 0;
	std::size_t giveCount = 0;
	std::size_t lastTakeSize = 0;
	std::size_t lastTakeAlignment = 0;
	std::size_t lastGiveSize = 0;
	void* lastGiveData = nullptr;
	std::size_t callsWithLock = 0;
	std::size_t callsWithoutLock = 0;
	bool refuse = false;


private:
	CellHeapManager<> cells;


public:
	void* Take(std::size_t size, std::size_t alignment) {
		takeCount++;
		lastTakeSize = size;
		lastTakeAlignment = alignment;
		RecordLock();

		if (refuse) {
			return nullptr;
		}

		return cells.Take(size, alignment);
	}


	void Give(void* data, std::size_t size) {
		giveCount++;
		lastGiveSize = size;
		lastGiveData = data;
		RecordLock();

		cells.Give(data, size);
	}


	std::size_t BusyCells() const {
		return cells.BusyCells();
	}


private:
	void RecordLock() {
		if (TrackingLock::held) {
			callsWithLock++;
		} else {
			callsWithoutLock++;
		}
	}
};


using TestHeap = Memory::ManagedHeap<RecordingCellManager, 16, TrackingLock, CountingOom>;
using SmallHeap = Memory::ManagedHeap<RecordingCellManager, 2, TrackingLock, CountingOom>;


inline void ResetTracking() {
	TrackingLock::Reset();
	CountingOom::Reset();
}
