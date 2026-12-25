#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

#include "BenchProtocol.h"
#include "UsbBackend.h"

enum class Command : std::uint8_t {
	None,
	List,
	Info,
	Counters,
	In,
	Out,
	Loopback,
	SourceSink,
	Reconnect,
	FillFlash,
	SelectSource
};

inline constexpr std::uint32_t DefaultInflight = 8;
inline constexpr std::uint32_t MaxInflight = 32;
inline constexpr std::size_t DefaultTransferBytes = 65536;
inline constexpr std::size_t MaxTransferBytes = 1024 * 1024;
inline constexpr std::uint64_t MaxReconnectMs = 60000;

struct Options {
	Command command = Command::None;
	BackendKind backend = BackendKind::LibUsb;
	std::uint32_t inflight = DefaultInflight;
	std::size_t transferSize = DefaultTransferBytes;
	std::uint64_t bytes = 0;
	std::uint64_t reconnectMs = 0;
	// The source named by "source ram|flash", or by "--source" on in. Empty when neither is given.
	std::optional<BenchProtocol::Source> source{};
	std::string serial{};
	bool allDevices = false;
};

enum class ParseResult : std::uint8_t {
	Ok,
	Help,
	Error
};

ParseResult ParseOptions(int argc, char** argv, Options& options, std::string& error);

// wValue of FillFlash: the length in FlashBlockBytes units.
std::uint16_t FlashBlocksValue(std::uint64_t bytes);

// wValue of SelectSource.
std::uint16_t SourceValue(BenchProtocol::Source source);

std::string UsageText();
