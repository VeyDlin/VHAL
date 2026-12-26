#pragma once
// The service that the peripheral serves and the central checks, and the values both roles agree on: the UUIDs, the command that starts a
// send, and the status that the peripheral counts. Both roles include this header, so each layout is written once.
#include <Adapter/BleAdapter.h>
#include <Utilities/Data/ByteConverter.h>
#include <Utilities/DataTypes.h>
#include <cstddef>


namespace BleLoop {


// The name of the peripheral. With the service UUID the advertisement has no room for it, so it goes to the scan response.
inline constexpr const char* peripheralName = "VHAL-BleLoop";

inline constexpr BleAdapter::Uuid serviceUuid = "B1E50000-0000-4000-8000-000000000001";
inline constexpr BleAdapter::Uuid constantUuid = "B1E50000-0000-4000-8000-000000000002";
inline constexpr BleAdapter::Uuid refreshedUuid = "B1E50000-0000-4000-8000-000000000003";
inline constexpr BleAdapter::Uuid longUuid = "B1E50000-0000-4000-8000-000000000004";
inline constexpr BleAdapter::Uuid valueUuid = "B1E50000-0000-4000-8000-000000000005";
inline constexpr BleAdapter::Uuid commandUuid = "B1E50000-0000-4000-8000-000000000006";
inline constexpr BleAdapter::Uuid fastWriteUuid = "B1E50000-0000-4000-8000-000000000007";
inline constexpr BleAdapter::Uuid notifyUuid = "B1E50000-0000-4000-8000-000000000008";
inline constexpr BleAdapter::Uuid indicateUuid = "B1E50000-0000-4000-8000-000000000009";
inline constexpr BleAdapter::Uuid statusUuid = "B1E50000-0000-4000-8000-00000000000A";
inline constexpr BleAdapter::Uuid userDescriptionUuid = 0x2901;

// The second service, which holds the protected value. It is in the table only when the peripheral can encrypt.
inline constexpr BleAdapter::Uuid protectedServiceUuid = "B1E50000-0000-4000-8000-0000000000C0";
inline constexpr BleAdapter::Uuid protectedUuid = "B1E50000-0000-4000-8000-0000000000CB";


// The text of the constant characteristic, which is in flash.
inline constexpr uint8 constantText[] = { 'v', 'h', 'a', 'l', '-', 'b', 'l', 'e', '-', 'l', 'o', 'o', 'p' };

// The text of the user description of the notify characteristic.
inline constexpr uint8 userDescriptionText[] = { 'n', 'o', 't', 'i', 'f', 'y', ' ', 'n', 'u', 'm', 'b', 'e', 'r' };


// The sizes of the values. A number is four bytes, little-endian. A write without response carries a two-byte number, so that it and the
// status fit the 22 bytes that one read or write PDU holds at the default MTU of 23.
inline constexpr uint16 numberSize = 4U;
inline constexpr uint16 longValueSize = 200U;
inline constexpr uint16 fastWriteSize = 20U;
inline constexpr uint16 fastNumberSize = 2U;
inline constexpr uint16 fastPayloadStart = 2U;


// The numbers of each case.
inline constexpr uint32 notifyCount = 200U;
inline constexpr uint32 indicateCount = 20U;
inline constexpr uint32 fastWriteCount = 50U;
inline constexpr uint32 silentCount = 20U;
inline constexpr uint32 connectionCount = 10U;


// The largest count that a command may ask for. A larger count is refused and counted in the status.
inline constexpr uint32 maxCommandCount = notifyCount;


// The operations of the command characteristic.
inline constexpr uint32 operationNotify = 1U;
inline constexpr uint32 operationIndicate = 2U;
inline constexpr uint32 operationDisconnect = 3U;
inline constexpr uint32 operationProtectedNotify = 4U;

// The number of values that the protected case asks for.
inline constexpr uint32 protectedCount = 5U;


// Written to the command characteristic. The peripheral sends count numbers on the characteristic that the operation names, or
// disconnects the central.
struct Command {
	uint32 operation = 0U;
	uint32 count = 0U;
};


// What the peripheral counts since it started. The counts are 16 bits and wrap: the central compares differences, and the numbers of the
// writes wrap in the same way. The central reads it: after writes without response, to compare the writes that arrived, and after a
// connection, to compare the connections and the disconnections with its own.
struct Status {
	uint16 connections = 0U;
	uint16 disconnections = 0U;
	uint16 fastWrites = 0U;
	uint16 fastWritesOutOfOrder = 0U;
	uint16 fastWritesCorrupt = 0U;
	uint16 nextFastWrite = 0U;
	uint16 commandsDone = 0U;
	uint16 protectedPresent = 0U;
	uint16 rejectedCommands = 0U;
};


// The byte of the long value at index. The central checks all of the value against it.
inline constexpr uint8 LongValueByte(std::size_t index) {
	return static_cast<uint8>(index * 7U + 13U);
}


// The byte of a write without response at index, from index fastPayloadStart on. It depends on the write's number.
inline constexpr uint8 FastPayloadByte(uint16 number, std::size_t index) {
	return static_cast<uint8>(number + index * 3U);
}


}
