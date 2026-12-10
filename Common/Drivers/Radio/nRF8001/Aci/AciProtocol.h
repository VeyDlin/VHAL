#pragma once
#include <VHAL.h>


// Citations of the old nRF8001 driver (`nRF8001.h`, `BLE*.h`, `utility/...`) refer to it as it was at commit d693b65, before it was removed.
//
// The protocol of the nRF8001 Application Controller Interface (ACI): the opcodes, the status codes and the field offsets of
// the frames. Every value is a fact of the Nordic headers that the old driver ships beside this folder, in utility/. The
// citations name the file and the line: "aci_cmds.h:67" is line 67 of utility/aci_cmds.h.
//
// A frame on the wire is one length byte, then the bytes the length counts: the opcode and the parameters. The length byte
// is the first byte of AciFrame::bytes, so a frame of n bytes after the length has bytes[0] = n and bytes[1] = the opcode.
// The offsets below count from the start of the frame, the length byte at 0 (the old driver's OFFSET_ACI_EVT_T_* values
// from aci_protocol_defines.h are these numbers, plus the field offset inside the parameters).
class AciProtocol {
public:
	// Largest frame, length byte included. aci.h:53 (ACI_PACKET_MAX_LEN).
	static constexpr uint8 maxFrameSize = 32;

	// Largest number of bytes after the length byte that the SPI transfer carries. hal_aci_tl.h:51 (HAL_ACI_MAX_LENGTH).
	static constexpr uint8 maxLength = 31;

	// Data of one pipe packet: the transmit limit is 20 bytes, aci.h:68 (ACI_PIPE_TX_DATA_MAX_LEN).
	static constexpr uint8 maxPipeTxData = 20;

	// The read-dynamic-data chunk limit the old driver keeps: nRF8001.h:21 (DYNAMIC_DATA_MAX_CHUNK_SIZE).
	static constexpr uint8 maxDynamicChunk = 26;

	// The pipe number that no pipe carries, aci.h:93 (ACI_PIPE_INVALID).
	static constexpr uint8 invalidPipe = 0xFF;


	// Command opcodes, aci_cmds.h:46 to aci_cmds.h:171.
	static constexpr uint8 cmdSetup = 0x06;                  // aci_cmds.h:67
	static constexpr uint8 cmdReadDynamicData = 0x07;        // aci_cmds.h:71
	static constexpr uint8 cmdWriteDynamicData = 0x08;       // aci_cmds.h:75
	static constexpr uint8 cmdGetDeviceAddress = 0x0A;       // aci_cmds.h:83
	static constexpr uint8 cmdSetLocalData = 0x0D;           // aci_cmds.h:95
	static constexpr uint8 cmdConnect = 0x0F;                // aci_cmds.h:103
	static constexpr uint8 cmdBond = 0x10;                   // aci_cmds.h:107
	static constexpr uint8 cmdDisconnect = 0x11;             // aci_cmds.h:111
	static constexpr uint8 cmdSetTxPower = 0x12;             // aci_cmds.h:115
	static constexpr uint8 cmdSendData = 0x15;               // aci_cmds.h:127
	static constexpr uint8 cmdSendDataAck = 0x16;            // aci_cmds.h:131
	static constexpr uint8 cmdSendDataNack = 0x18;           // aci_cmds.h:139
	static constexpr uint8 cmdBroadcast = 0x1C;              // aci_cmds.h:155
	static constexpr uint8 cmdBondSecurityRequest = 0x1D;    // aci_cmds.h:159 (ACI_CMD_BOND_SECURITY_REQUEST)


	// Event opcodes, aci_evts.h:48 to aci_evts.h:106.
	static constexpr uint8 evtDeviceStarted = 0x81;          // aci_evts.h:48
	static constexpr uint8 evtHwError = 0x83;                // aci_evts.h:56
	static constexpr uint8 evtCmdRsp = 0x84;                 // aci_evts.h:60
	static constexpr uint8 evtConnected = 0x85;              // aci_evts.h:64
	static constexpr uint8 evtDisconnected = 0x86;           // aci_evts.h:68
	static constexpr uint8 evtBondStatus = 0x87;             // aci_evts.h:72
	static constexpr uint8 evtPipeStatus = 0x88;             // aci_evts.h:76
	static constexpr uint8 evtDataCredit = 0x8A;             // aci_evts.h:86
	static constexpr uint8 evtDataReceived = 0x8C;           // aci_evts.h:94
	static constexpr uint8 evtPipeError = 0x8D;              // aci_evts.h:98


	// Device operation modes, aci.h:160 and aci.h:161.
	static constexpr uint8 modeSetup = 0x02;                 // aci.h:160 (ACI_DEVICE_SETUP)
	static constexpr uint8 modeStandby = 0x03;               // aci.h:161 (ACI_DEVICE_STANDBY)


	// Status codes, aci.h:481 to aci.h:573.
	static constexpr uint8 statusSuccess = 0x00;             // aci.h:481
	static constexpr uint8 statusTransactionContinue = 0x01; // aci.h:485
	static constexpr uint8 statusTransactionComplete = 0x02; // aci.h:489
	static constexpr uint8 statusErrorBusy = 0x86;           // aci.h:521
	static constexpr uint8 statusErrorBondRequired = 0x8D;   // aci.h:549
	static constexpr uint8 statusErrorDataSize = 0x8F;       // aci.h:557
	static constexpr uint8 statusErrorCreditNotAvailable = 0x91; // aci.h:565
	static constexpr uint8 statusErrorPeerAttError = 0x92;   // aci.h:569
	static constexpr uint8 statusErrorAdvertisingTimeout = 0x93; // aci.h:573


	// The advertising interval unit: the old driver turns milliseconds into units with 16 / 10 (nRF8001.h:1385), that is 0.625 ms
	// per unit. The connect, bond and broadcast commands count these units.
	static constexpr uint16 advertisingUnitTenthsMs = 16;

	// Bond status code of a successful bond, aci.h:406 (ACI_BOND_STATUS_SUCCESS).
	static constexpr uint8 bondStatusSuccess = 0x00;

	// The disconnect reason that terminates a connection, aci.h:171 (ACI_REASON_TERMINATE).
	static constexpr uint8 reasonTerminate = 0x01;

	// Output power levels, aci.h:146 to aci.h:149, from the lowest to the highest.
	static constexpr uint8 powerMinus18DbmCode = 0x00;       // aci.h:146
	static constexpr uint8 powerMinus12DbmCode = 0x01;       // aci.h:147
	static constexpr uint8 powerMinus6DbmCode = 0x02;        // aci.h:148
	static constexpr uint8 power0DbmCode = 0x03;             // aci.h:149

	// Length of each command after the length byte (the opcode and the parameters): acilib.h:33 to acilib.h:59.
	static constexpr uint8 lengthSetLocalDataBase = 2;       // acilib.h:33 (MSG_SET_LOCAL_DATA_BASE_LEN)
	static constexpr uint8 lengthConnect = 5;                // acilib.h:34 (MSG_CONNECT_LEN)
	static constexpr uint8 lengthBond = 5;                   // acilib.h:35 (MSG_BOND_LEN)
	static constexpr uint8 lengthDisconnect = 2;             // acilib.h:36 (MSG_DISCONNECT_LEN)
	static constexpr uint8 lengthSetTxPower = 2;             // acilib.h:39 (MSG_SET_RADIO_TX_POWER_LEN)
	static constexpr uint8 lengthGetDeviceAddress = 1;       // acilib.h:40 (MSG_GET_DEVICE_ADDR_LEN)
	static constexpr uint8 lengthSendDataBase = 2;           // acilib.h:41 (MSG_SEND_DATA_BASE_LEN)
	static constexpr uint8 lengthAck = 2;                    // acilib.h:56 (MSG_ACK_LEN)
	static constexpr uint8 lengthNack = 3;                   // acilib.h:57 (MSG_NACK_LEN)
	static constexpr uint8 lengthBroadcast = 5;              // acilib.h:58 (MSG_BROADCAST_LEN)
	static constexpr uint8 lengthBondSecurityRequest = 1;    // acilib.cpp:224 (the opcode alone)
	static constexpr uint8 lengthReadDynamicData = 1;        // acilib.cpp:150 (the length the encoder writes)
	static constexpr uint8 lengthWriteDynamicDataBase = 2;   // acilib.h:46 (MSG_WRITE_DYNAMIC_DATA_BASE_LEN)


	// Offsets inside a frame, from the length byte: aci_protocol_defines.h. The event payload starts at 2.
	static constexpr uint8 eventOpcodeOffset = 1;            // aci_protocol_defines.h:171 (OFFSET_ACI_EVT_T_EVT_OPCODE)
	static constexpr uint8 eventPayloadOffset = 2;           // aci_protocol_defines.h:172 (OFFSET_ACI_EVT_T_DEVICE_STARTED)
	static constexpr uint8 commandOpcodeOffset = 1;          // aci_protocol_defines.h:81 (OFFSET_ACI_CMD_T_CMD_OPCODE)

	// Device started: operation mode, hardware error flag, credit available. aci_protocol_defines.h:103 to :105.
	static constexpr uint8 deviceStartedModeOffset = 2;
	static constexpr uint8 deviceStartedHwErrorOffset = 3;
	static constexpr uint8 deviceStartedCreditOffset = 4;

	// Command response: opcode, status, then the response payload from offset 4. aci_protocol_defines.h:128 to :131.
	static constexpr uint8 cmdRspOpcodeOffset = 2;
	static constexpr uint8 cmdRspStatusOffset = 3;
	static constexpr uint8 cmdRspReadSeqOffset = 4;          // aci_protocol_defines.h:131 (read dynamic data, seq_no)
	static constexpr uint8 cmdRspReadDataOffset = 5;         // aci_protocol_defines.h:112 (dynamic_data)
	static constexpr uint8 cmdRspAddressOffset = 4;          // aci_protocol_defines.h:122 (bd_addr_own)
	static constexpr uint8 cmdRspAddressTypeOffset = 10;     // aci_protocol_defines.h:123 (bd_addr_type, 6 after the address)

	// Connected: the peer address type, then the six address bytes, least significant first. aci_protocol_defines.h:136-137.
	static constexpr uint8 connectedAddressTypeOffset = 2;
	static constexpr uint8 connectedAddressOffset = 3;
	static constexpr uint8 connectedAddressSize = 6;

	// Disconnected: the ACI status, then the link status. aci_protocol_defines.h:145-146.
	static constexpr uint8 disconnectedAciStatusOffset = 2;

	// Bond status: the status code. aci_protocol_defines.h:147.
	static constexpr uint8 bondStatusCodeOffset = 2;

	// Pipe status: 8 bytes of open pipes, then 8 bytes of closed pipes. aci_protocol_defines.h:153-154.
	static constexpr uint8 pipeStatusOpenOffset = 2;
	static constexpr uint8 pipeStatusBitmapSize = 8;

	// Data credit: the number of packets. aci_protocol_defines.h:161.
	static constexpr uint8 dataCreditOffset = 2;

	// Data received: the pipe, then the data from offset 3. aci_protocol_defines.h:41 and :42, :163.
	static constexpr uint8 dataReceivedPipeOffset = 2;
	static constexpr uint8 dataReceivedDataOffset = 3;

	// Pipe error: the pipe, the error code, then the error data. aci_protocol_defines.h:165-166.
	static constexpr uint8 pipeErrorPipeOffset = 2;
	static constexpr uint8 pipeErrorCodeOffset = 3;


	// The setup message: the length, the opcode 06h, the block type with the high nibble of the offset, the low byte of the
	// offset, then the data. The block type of each part of the table is the value the old driver writes, nRF8001.h:1515
	// (type << 4, then the high nibble of the offset). Block types: nRF8001.h:330 to :798.
	static constexpr uint8 setupMessageHeaderSize = 4;       // length, opcode, type, offset
	static constexpr uint8 setupMaxData = 28;                // nRF8001.h:19 (MAX_ATTRIBUTE_VALUE_PER_SETUP_MSG)
	static constexpr uint8 setupBlockGatt = 0x2;             // nRF8001.h:348 (the attribute table)
	static constexpr uint8 setupBlockPipe = 0x4;             // nRF8001.h:714 (the local pipes)
	static constexpr uint8 setupBlockCrc = 0xF;              // nRF8001.h:798 (the closing CRC)
};


// One ACI frame: the length byte, then the bytes it counts.
struct AciFrame {
	uint8 bytes[AciProtocol::maxFrameSize] = {};
};
