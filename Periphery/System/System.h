#pragma once
#include <Utilities/DataTypes.h>
#include <Utilities/Callback/Function.h>
#include <Utilities/Result/Result.h>
#include <limits>
#include <string_view>


#define ___SystemGetMacro(_1, _2, NAME, ...) NAME

#define ___SystemAssert1(condition) System::CriticalError(#condition, __FILENAME_ONLY__, __LINE__)
#define ___SystemAssert2(condition, message) System::CriticalError(message, __FILENAME_ONLY__, __LINE__)

#define ___SystemAbort1() System::CriticalError(nullptr, __FILENAME_ONLY__, __LINE__)
#define ___SystemAbort2(message) System::CriticalError(message, __FILENAME_ONLY__, __LINE__)

#ifdef VHAL_FULL_ASSERT
	#define SystemAssert(...) ___SystemGetMacro(__VA_ARGS__, ___SystemAssert2, ___SystemAssert1)(__VA_ARGS__)
	#define SystemAbort(...) ___SystemGetMacro(__VA_ARGS__, ___SystemAbort2, ___SystemAbort1)(__VA_ARGS__)
#else
	#define SystemAssert(condition, ...) if (!(condition)) { System::Abort(); }
	#define SystemAbort(...) System::Abort()
#endif

#ifdef VHAL_SYSTEM_CONSOLE
	class Console;
#endif
extern "C" uint32 SystemCoreClock;


class System {
public:
#ifdef VHAL_SYSTEM_CONSOLE
	static Console &console;
#endif
	static Callback::Function<void(const char *message, const char *file, uint32 line)> criticalErrorHandle;
	static Callback::Function<bool(uint32 delay)> rtosDelayMsHandle;
#if !defined(VHAL_ZEPHYR)
	// The low 32 bits of the tick. Only TickHandler writes it. Read it through GetTick32(). The Zephyr port does not use it:
	// its GetTick32 reads the kernel's uptime.
	static volatile uint32 tickLow;
#endif

	typedef union {
	    struct {
			uint8 waferX : 8;			// X coordinate on wafer
			uint8 waferY : 8;			// Y coordinate on wafer
			uint8 waferNumber : 8;		// Wafer number
			uint8 lotNumber : 8;		// Lot number (LSB)
			uint32 lotNumberCont : 24;	// Lot number continuation
			uint8 reserved : 8;			// [reserved]
			uint32 unique : 32;			// Unique ID
	    } _APacked fields;
	    uint32 words[3];
	    uint8 bytes[12];
	} DeviceId;


private:
	static volatile uint64 tickCounter;
	static uint32 msPerTick;


public:
    static void Init();
    static void InitPlatform();
    static void TickHandler();
    static void SetWriteHandler(Callback::Function<void(const char* string, size_t size)> handler);
    static void SetReadHandler(Callback::Function<int()> handler);
    static uint64 GetTick();
    // The low 32 bits of the tick, in one aligned read with no critical section. The value wraps about every 49.7 days, so
    // compare two readings with unsigned subtraction: (now - start) >= timeout stays right across the wrap.
#if defined(VHAL_ZEPHYR)
    // Defined in the Zephyr port. Not inline, so this header does not include Zephyr's kernel headers.
    static uint32 GetTick32();
#else
    static inline uint32 GetTick32() {
        return tickLow;
    }
#endif
    static uint64 GetMs();
    static uint32 GetCoreTick();
    static uint32 GetCoreClock();
    static void DelayMs(uint32 delay);
    static void DelayUs(uint32 delay);
    static void Reset();
	static DeviceId GetDeviceId();
    // true enters, false leaves. Sections nest on every port: only the outermost leave restores the interrupt state that the
    // outermost enter found. Keep sections short; never block inside one.
    static void CriticalSection(bool isEnable);
    static void Abort(const char* message = nullptr, const char* file = nullptr, uint32 line = 0);
    static void CriticalError(const char* message = nullptr, const char* file = nullptr, uint32 line = 0);
    static bool IsInterrupt();


private:
	static bool InitDelayUs();
};
