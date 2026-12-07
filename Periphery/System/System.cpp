#include <VHAL.h>
#include <Utilities/Callback/Function.h>
#include <Utilities/Time/Ticks.h>
#include <string_view>
#ifdef VHAL_SYSTEM_CONSOLE
	#include <Utilities/Console/Console.h>
#endif


volatile uint64 System::tickCounter = 0;
volatile uint32 System::tickLow = 0;
uint32 System::msPerTick = 1;

Callback::Function<void(const char *message, const char *file, uint32 line)> System::criticalErrorHandle = nullptr;
Callback::Function<bool(uint32 delay)> System::rtosDelayMsHandle = nullptr;


#ifdef VHAL_SYSTEM_CONSOLE
	Console& System::console = []() -> Console& {
		static Console instance;
		return instance;
	}();
#endif


// The console keeps its handlers in Common/, as a standard function wrapper. An empty Function is passed as nullptr, so the
// console keeps no handler; a non-empty one is wrapped, and the wrapper calls it.
void System::SetWriteHandler(Callback::Function<void(const char* string, size_t size)> handler) {
#ifdef VHAL_SYSTEM_CONSOLE
	if (handler) {
		console.SetWriteHandler(handler);
	} else {
		console.SetWriteHandler(nullptr);
	}
#endif
}


void System::SetReadHandler(Callback::Function<int()> handler) {
#ifdef VHAL_SYSTEM_CONSOLE
	if (handler) {
		console.SetReadHandler(handler);
	} else {
		console.SetReadHandler(nullptr);
	}
#endif
}


void System::Init() {
    InitDelayUs();
    InitPlatform();
}


void System::TickHandler() {
	uint64 tick = tickCounter + 1;
	tickCounter = tick;
	tickLow = static_cast<uint32>(tick);
}


uint64 System::GetTick() {
    CriticalSection(true);
	uint64 tick = tickCounter;
    CriticalSection(false);
    return tick;
}


uint64 System::GetMs() {
    return GetTick() * msPerTick;
}


uint32 System::GetCoreClock() {
    return SystemCoreClock;
}


void System::DelayMs(uint32 delay) {
    if (rtosDelayMsHandle) {
        if(rtosDelayMsHandle(delay)) {
        	return;
        }
    }
    // The tick is 64-bit: the end is kept at that width, so the wait is right after 2^32 ticks too.
    uint64 endTick = GetTick() + delay / msPerTick;
    while (!Ticks::Reached(GetTick(), endTick)) {
    }
}


void System::Abort(const char* message, const char* file, uint32_t line) {
    CriticalSection(true);
    while (true);
}


void System::CriticalError(const char* message, const char* file, uint32_t line) {
	#ifdef VHAL_SYSTEM_CONSOLE
        console << Console::error << "System critical error" << Console::endl;
        if (line != 0) {
            console << "Line: " << line << Console::endl;
        }
        if (file != nullptr) {
            console << "File: " << file << Console::endl;
        }
        if (message != nullptr) {
            console << "Message: " << message << Console::endl;
        }
	#endif

    if (criticalErrorHandle) {
        criticalErrorHandle(const_cast<char*>(message), const_cast<char*>(file), line);
    }

    Abort();
}



// printf support
#if defined(VHAL_SYSTEM_CONSOLE) && defined(VHAL_SYSTEM_CONSOLE_RUNTIME)
	extern "C" {
		int _read(int file, char *ptr, int len) {
			return System::console.Read(ptr, len);
		}

		int _write(int file, char *ptr, int len) {
			return System::console.Write(reinterpret_cast<const char*>(ptr), len);
		}
	}
#endif



#ifdef USE_FULL_ASSERT
 	void assert_failed(uint8* file, uint32 line) {
 		System::CriticalError(nullptr, file, line);
 	}
#endif
