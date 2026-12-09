#pragma once
#include <Utilities/Checksum/CRC/Engine/CrcBitwise.h>
#include <Utilities/Checksum/CRC/Engine/CrcNibble.h>
#include <Utilities/Checksum/CRC/Engine/CrcSlicing.h>
#include <Utilities/Checksum/CRC/Engine/CrcTable.h>
#include <Utilities/Checksum/CRC/Preset/Crc32IsoHdlc.h>
#include <Utilities/DataTypes.h>


namespace VUB {


// The engine of the transfer CRC-32 (RequestsOptions::transferCrcEngine). Every engine gives the same CRC, so the two ends of a transfer may
// use different engines. bitwise is the default and keeps no table. nibble keeps a 16-entry table and takes two lookups per byte. table keeps
// a 256-entry table, 1 KB for CRC-32, and takes one lookup per byte. slicing keeps eight 256-entry tables, 8 KB for CRC-32, and takes eight
// bytes per step.
enum class CrcEngine : uint8 {
	bitwise,
	nibble,
	table,
	slicing
};


// The engine type of a CrcEngine value.
template<CrcEngine Engine>
struct CrcEngineOf;


template<>
struct CrcEngineOf<CrcEngine::bitwise> {
	using Type = Checksum::CrcBitwise;
};


template<>
struct CrcEngineOf<CrcEngine::nibble> {
	using Type = Checksum::CrcNibble;
};


template<>
struct CrcEngineOf<CrcEngine::table> {
	using Type = Checksum::CrcTable;
};


template<>
struct CrcEngineOf<CrcEngine::slicing> {
	using Type = Checksum::CrcSlicing;
};


// The CRC-32 of a transfer (Checksum::Crc32IsoHdlc) with the engine of the value.
template<CrcEngine Engine>
using TransferCrcOf = Checksum::Crc32IsoHdlc::With<typename CrcEngineOf<Engine>::Type>;


}
