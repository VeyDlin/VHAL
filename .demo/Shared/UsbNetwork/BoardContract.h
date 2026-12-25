#pragma once
#include <Adapter/UsbDeviceAdapter.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <concepts>
#include <span>
#include <string_view>


// What the network demo needs from its board. Each board has a Board.h beside its demo's Application folder, with a class Board that
// gives these members. The demo calls them as Board::Name, and DemoUsbNetwork.cpp states the concept below, so a board that lacks one
// fails to compile there.
//
// The functions:
//   UsbAdapter()        the USB device controller, as UsbDeviceAdapter (a reference)
//   ReadUniqueId(span)  the chip's unique ID, UniqueIdSize bytes
//   RandomWord()        a random 32-bit word; a hardware generator where the chip has one
//   RandomSamples()     the number of samples that gave the random source its seed, or notSupported where there is no such seed
//   NowMs()             the millisecond clock of the stack
//   StartScheduler()    starts the kernel, after the threads are created; nothing where the board runs no kernel of the demo's own
//
// The constants: ChipName and RandomSourceNote (the text of the pages), UniqueIdSize, the stack depths of the threads in words
// (OS::StackWords() turns them into the kernel's unit), the TCP sizes, the pieces that the services write (a piece smaller than a segment
// of 1460 bytes is a packet of its own, and small packets cost the rate), the NCM queue sizes and ProductId (the USB product of the board).
// HighSpeed is true on a board whose USB device runs at high speed: its descriptors then have the high-speed forms, and the port is asked
// for highSpeed. A full-speed board gives false.
template<typename BoardType>
concept UsbNetworkBoard = requires(std::span<uint8, BoardType::UniqueIdSize> uniqueId) {
	{ BoardType::UsbAdapter() } -> std::convertible_to<UsbDeviceAdapter&>;
	{ BoardType::ReadUniqueId(uniqueId) } -> std::same_as<void>;
	{ BoardType::RandomWord() } -> std::same_as<uint32>;
	{ BoardType::RandomSamples() } -> std::same_as<Result<uint32>>;
	{ BoardType::NowMs() } -> std::same_as<uint32>;
	{ BoardType::StartScheduler() } -> std::same_as<void>;
	{ BoardType::ChipName } -> std::convertible_to<std::string_view>;
	{ BoardType::RandomSourceNote } -> std::convertible_to<std::string_view>;
	BoardType::UniqueIdSize;
	BoardType::RunnerStackWords;
	BoardType::WebStackWords;
	BoardType::StreamStackWords;
	BoardType::TcpConnections;
	BoardType::TcpRingBytes;
	BoardType::StreamBufferBytes;
	BoardType::HttpWriteBufferBytes;
	BoardType::NcmInNtbBytes;
	BoardType::NcmOutNtbBytes;
	BoardType::NcmTxFrames;
	BoardType::NcmRxFrames;
	BoardType::ProductId;
	BoardType::HighSpeed;
};
