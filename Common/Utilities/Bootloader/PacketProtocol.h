#pragma once
#include <VHAL.h>
#include "ICommunication.h"
#include <Utilities/Buffer/RingBuffer.h>
#include <Utilities/Crypto/SHA/SHA256.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Time/Ticks.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <optional>
#include <span>


// The packet protocol of the bootloader over an ICommunication: 0xAA command packets and 0xBB responses, the sequence of Write, the
// reply waiting for a busy transport, the Erase reply that comes when the erase ends, the streaming Read position, and the map of each
// command to an operation of the image core. The core (ImageCore, or a loader that derives from it) is held by reference, not owned.
template<typename Core, size_t RxBufferSize = 1024, size_t PacketDataMaxSize = 240>
class PacketProtocol {
public:
    using BootloaderStatus = typename Core::BootloaderStatus;
    using FirmwareHeader = typename Core::FirmwareHeader;

    // Bootloader commands
    enum class Command : uint8 {
        Ping = 0x01,         // Connection check
        GetInfo = 0x02,      // Get device information
        Erase = 0x10,        // Erase memory region
        Write = 0x11,        // Write data to memory
        Read = 0x12,         // Read data from memory
        Verify = 0x13,       // Verify firmware integrity
        Finalize = 0x14,     // Finalize firmware (set valid status)
        ResetWritePos = 0x15, // Reset write position to 0
        ResetReadPos = 0x16,  // Reset read position to 0
        GetHash = 0x17,      // Get SHA256 hash of raw data sent so far
        SetIV = 0x18,        // Set the IV/initial counter of the next image (AES bootloaders)
        Start = 0x20,        // Start application
        Reset = 0x21,        // Reset device
        GetStatus = 0x30,    // Get current status
        UnlockDevice = 0x40, // Remove RDP protection (requires password)
        UserData = 0x50      // Read/write user data (battery, IV*, etc.)
    };

    // Command packet
    struct CommandPacket {
        uint8 header = 0xAA;     // Packet start marker
        uint8 sequence;          // Packet sequence number
        Command command;         // Command code
        uint8 length;            // Data length in packet
        std::array<uint8, PacketDataMaxSize> data; // Command data
    } _APacked;

    // Response packet
    struct ResponsePacket {
        uint8 header = 0xBB;     // Response start marker
        uint8 sequence;          // Echo of sequence number
        BootloaderStatus status;           // Command execution status
        uint8 length;            // Response data length
        std::array<uint8, PacketDataMaxSize> data; // Response data
    } _APacked;

    // Partial packet timeout in ms (0 disables). Measured from the moment an incomplete packet reaches the front of the
    // receive buffer; its header byte is dropped once this time has passed. Must be longer than the transport needs for
    // one full packet including its retries (CompactStreamingProtocol retries a fragment after 5 s)
    uint32 packetTimeoutMs = 10000;


private:
    Core& core;
    ICommunication& communication;

    // Buffer for receiving data
    RingBuffer<uint8, RxBufferSize> receiveBuffer;

    // Sequence of the command being processed
    uint8 currentSequence = 0;

    // Incomplete packet at the front of the receive buffer and the time it was first seen (ms)
    bool partialPacketPending = false;
    uint32 partialPacketSinceMs = 0;

    // One response waiting for the transport to become ready (SendData returned busy)
    bool hasPendingResponse = false;
    ResponsePacket pendingResponse{};
    size_t pendingResponseSize = 0;

    // Read size to advance once the queued Read response is actually sent (0 = no Read is queued)
    uint32 pendingReadAdvance = 0;

    // Streaming Read position
    uint32 readPosition = 0;

    // Sequence of the Erase whose reply is sent when the erase ends
    uint8 eraseSequence = 0;

    // Last accepted Write, used to answer a retry of the same packet without touching the data
    bool hasLastWriteSequence = false;
    uint8 lastWriteSequence = 0;
    BootloaderStatus lastWriteStatus = BootloaderStatus::Success;

    // SHA-256 of the raw Write payloads the core accepted since the write stream last restarted (before decryption). GetHash answers
    // from it. The stream restarts where the core's does: Erase, ResetWritePos and SetInitializationVector
    SHA256 dataHasher;


public:
    PacketProtocol(ICommunication& comm, Core& coreRef) : core(coreRef), communication(comm) {
        communication.SetDataReceivedCallback(
            [this](std::span<const uint8> data) {
                OnDataReceived(data);
            }
        );
    }


    // Initializes the image, then the transport, then the image again. A status other than ok stops the bootloader
    ResultStatus Initialize() {
        ResultStatus prepared = core.PrepareInitialization();
        if (prepared != ResultStatus::ok) {
            return prepared;
        }

        ResultStatus transportStatus = communication.Initialize();
        if (transportStatus != ResultStatus::ok) {
            return transportStatus;
        }

        return core.CompleteInitialization();
    }


    void Process() {
        // 1. Poll communication (NRF8001, DMA, etc)
        communication.Process();

        // 2. Send a response that was queued while the transport was busy
        FlushPendingResponse();

        // 3. Incoming packets are handled only while no response is waiting to be sent
        ProcessReceivedPackets();

        // 4. The erase and the scheduled Start and Reset run only when no response is pending
        if (!hasPendingResponse) {
            RunEraseStep();
        }

        if (!hasPendingResponse) {
            core.RunScheduled();
        }
    }


protected:
    bool ReadPacket(CommandPacket& packet) {
        // Check size
        if (receiveBuffer.Size() < 4) {
            return false;
        }

        // Read header to determine size
        packet.header = receiveBuffer[0];
        packet.sequence = receiveBuffer[1];
        packet.command = static_cast<Command>(receiveBuffer[2]);
        packet.length = receiveBuffer[3];

        // Never copy more than the packet buffer holds (TryProcessPacket already drops such headers)
        if (packet.length > PacketDataMaxSize) {
            return false;
        }

        size_t totalSize = 4 + packet.length; // header + seq + cmd + len + data
        if (receiveBuffer.Size() < totalSize) {
            return false;
        }

        // Extract entire packet
        for (size_t i = 0; i < totalSize; i++) {
            Result<uint8> result = receiveBuffer.Pop();
            if (result.IsOk()) {
                reinterpret_cast<uint8*>(&packet)[i] = result.Value();
            } else {
                return false;
            }
        }

        return true;
    }


private:
    // Process received data
    // An empty span tells the protocol that the transport lost framing (reconnect).
    // Only partial input and the pending response are dropped; an erase, the write stream and the state are kept
    void OnDataReceived(std::span<const uint8> data) {
        if (data.empty()) {
            receiveBuffer.Clear();
            partialPacketPending = false;
            hasPendingResponse = false;
            pendingReadAdvance = 0;
            return;
        }

        for (uint8 byte : data) {
            receiveBuffer.Push(byte);
        }
    }


    void ProcessReceivedPackets() {
        while (!hasPendingResponse && TryProcessPacket()) {
        }
    }


    bool TryProcessPacket() {
        // Drop bytes until the buffer starts with the packet header
        while (receiveBuffer.Size() > 0) {
            Result<uint8> peek = receiveBuffer.Peek();
            if (peek.IsOk() && peek.Value() == 0xAA) {
                break;
            }
            receiveBuffer.Pop();
            partialPacketPending = false;
        }

        if (receiveBuffer.Size() == 0) {
            return false;
        }

        // Header, sequence, command and length are needed before anything else can be decided
        if (receiveBuffer.Size() < 4) {
            return DropStalledPacket();
        }

        // A length above the packet buffer can never be valid: drop only the header byte and resync on the next 0xAA
        if (static_cast<size_t>(receiveBuffer[3]) > PacketDataMaxSize) {
            uint8 sequence = receiveBuffer[1];
            receiveBuffer.Pop();
            partialPacketPending = false;
            SendError(sequence, BootloaderStatus::InvalidParameters);
            return true;
        }

        CommandPacket packet;
        if (!ReadPacket(packet)) {
            return DropStalledPacket();
        }

        partialPacketPending = false;
        ProcessCommand(packet);
        return true;
    }


    // Called for a header that is not followed by a complete packet yet.
    // The packet is timed from the moment it first reached the front of the buffer, not from the last received byte,
    // so steady traffic behind a stale header cannot keep it alive. Once it stalled longer than packetTimeoutMs,
    // its header byte is dropped so the parser resynchronises
    bool DropStalledPacket() {
        uint32 now = static_cast<uint32>(System::GetMs());
        if (!partialPacketPending) {
            partialPacketPending = true;
            partialPacketSinceMs = now;
            return false;
        }

        if (packetTimeoutMs == 0) {
            return false;
        }

        if (!Ticks::Exceeded(now, partialPacketSinceMs, packetTimeoutMs)) {
            return false;
        }

        receiveBuffer.Pop();
        partialPacketPending = false;
        return true;
    }


    void ProcessCommand(const CommandPacket& packet) {
        currentSequence = packet.sequence;

        switch (packet.command) {
            case Command::Ping:
                HandlePing();
                break;

            case Command::GetInfo:
                HandleGetInfo();
                break;

            case Command::Erase:
                HandleErase();
                break;

            case Command::Write:
                HandleWrite(packet);
                break;

            case Command::Read:
                HandleRead(packet);
                break;

            case Command::Verify:
                HandleVerify();
                break;

            case Command::Finalize:
                HandleFinalize(packet);
                break;

            case Command::ResetWritePos:
                HandleResetWritePos();
                break;

            case Command::ResetReadPos:
                HandleResetReadPos();
                break;

            case Command::GetHash:
                HandleGetHash();
                break;

            case Command::SetIV:
                HandleSetInitializationVector(packet);
                break;

            case Command::Start:
                HandleStart();
                break;

            case Command::Reset:
                HandleReset();
                break;

            case Command::GetStatus:
                HandleGetStatus();
                break;

            case Command::UnlockDevice:
                HandleUnlockDevice(packet);
                break;

            case Command::UserData:
                HandleUserData(packet);
                break;

            default:
                SendResponse(BootloaderStatus::InvalidCommand);
                break;
        }
    }


    // Command handlers
    void HandlePing() {
        SendResponse(BootloaderStatus::Success);
    }


    void HandleGetInfo() {
        typename Core::ImageInfo image = core.Info();

        struct DeviceInfo {
            uint64 bootloaderVersion;
            uint32 maxPacketSize;
            uint32 memoryStart;
            uint32 memorySize;
            uint8 protectionLevel;  // RDP level: 0 = Level0, 1 = Level1, 2 = Level2, 255 = Unknown
            uint8 accessDenied;     // Access status: 0 = allowed, 1 = denied
            uint8 packetDataMaxSize; // Largest packet data length (PacketDataMaxSize, capped at 255)
            uint8 cipher;           // 0 = none/unknown, 1 = AES-ECB, 2 = AES-CBC, 3 = AES-CTR
        } info;

        info.bootloaderVersion = image.bootloaderVersion;
        info.maxPacketSize = static_cast<uint32>(communication.GetMaxPacketSize());
        info.memoryStart = image.memoryStart;
        info.memorySize = image.memorySize;
        info.protectionLevel = image.protectionLevel;
        info.accessDenied = image.accessDenied;
        info.packetDataMaxSize = static_cast<uint8>(std::min<size_t>(PacketDataMaxSize, 255));
        info.cipher = image.cipher;

        SendResponse(BootloaderStatus::Success, std::span(reinterpret_cast<const uint8*>(&info), sizeof(info)));
    }


    void HandleErase() {
        BootloaderStatus status = core.BeginErase();
        if (status != BootloaderStatus::Success) {
            SendResponse(status);
            return;
        }

        // The reply comes from RunEraseStep() when the erase ends. A new image starts: the read position, the write
        // retry and the hash are reset
        eraseSequence = currentSequence;
        readPosition = 0;
        hasLastWriteSequence = false;
        dataHasher.Reset();
    }


    void HandleWrite(const CommandPacket& packet) {
        // Simple format: just data (no address/offset parameters)
        size_t dataSize = packet.length;

        BootloaderStatus gate = core.WriteGate(dataSize);
        if (gate != BootloaderStatus::Success) {
            SendResponse(gate);
            return;
        }

        // Retry of the last accepted Write: answer the same status, the data is not touched again
        if (hasLastWriteSequence && packet.sequence == lastWriteSequence) {
            SendResponse(lastWriteStatus);
            return;
        }

        // The hash takes the payload of a Write the core accepts, asked before the write moves the accumulator
        bool accepted = core.AcceptsWrite(dataSize);
        BootloaderStatus answer = core.WriteUnchecked(std::span<const uint8>(packet.data.data(), dataSize));
        if (accepted) {
            dataHasher.Update(std::span<const uint8>(packet.data.data(), dataSize));
        }

        // Remember the answer so a retry of this sequence gets the same one
        hasLastWriteSequence = true;
        lastWriteSequence = packet.sequence;
        lastWriteStatus = answer;
        SendResponse(answer);
    }


    void HandleRead(const CommandPacket& packet) {
        BootloaderStatus gate = core.ReadGate();
        if (gate != BootloaderStatus::Success) {
            SendResponse(gate);
            return;
        }

        // Offset form: 4-byte little-endian offset, retry-safe, does not move the streaming position
        if (packet.length == sizeof(uint32)) {
            uint32 offset = 0;
            std::memcpy(&offset, packet.data.data(), sizeof(uint32));
            SendRead(offset, false);
            return;
        }

        // Streaming form (no data) is the only other valid length
        if (packet.length != 0) {
            SendResponse(BootloaderStatus::InvalidParameters);
            return;
        }

        SendRead(readPosition, true);
    }


    // Sends the image data at 'offset' as a Success response, or the error. A streaming read moves the position once the answer
    // is sent, or when it is queued, when it is sent then
    void SendRead(uint32 offset, bool streaming) {
        std::array<uint8, PacketDataMaxSize> readData{};
        typename Core::ReadResult result = core.ReadUnchecked(offset, std::span<uint8>(readData.data(), readData.size()));

        if (result.status != BootloaderStatus::Success) {
            SendResponse(result.status);
            return;
        }

        bool sent = SendResponse(BootloaderStatus::Success, result.data);

        // The position moves only when the response was accepted; a queued one moves it when it is really sent
        if (streaming && sent) {
            if (hasPendingResponse) {
                pendingReadAdvance = result.bytesRead;
            } else {
                readPosition += result.bytesRead;
            }
        }
    }


    void HandleVerify() {
        SendResponse(core.Verify());
    }


    void HandleFinalize(const CommandPacket& packet) {
        BootloaderStatus gate = core.FinalizeGate();
        if (gate != BootloaderStatus::Success) {
            SendResponse(gate);
            return;
        }

        if (packet.length == sizeof(FirmwareHeader)) {
            // Expected FirmwareHeader from the host: size and CRC32 of the plaintext image, little-endian
            FirmwareHeader expected{};
            std::memcpy(&expected, packet.data.data(), sizeof(FirmwareHeader));
            SendResponse(core.FinalizeUnchecked(expected));
            return;
        }

        // Host sent no checksum: the core decides whether a legacy host may do that
        if (packet.length == 0) {
            SendResponse(core.FinalizeUnchecked(std::nullopt));
            return;
        }

        SendResponse(BootloaderStatus::InvalidParameters);
    }


    void HandleResetWritePos() {
        core.ResetWriteStream();
        hasLastWriteSequence = false;
        dataHasher.Reset();
        SendResponse(BootloaderStatus::Success);
    }


    void HandleResetReadPos() {
        readPosition = 0;
        SendResponse(BootloaderStatus::Success);
    }


    void HandleGetHash() {
        // Copy the running hash, so that it is not finalized
        SHA256 hasherCopy = dataHasher;
        std::array<uint8, 32> hash = hasherCopy.Finalize();
        SendResponse(BootloaderStatus::Success, std::span<const uint8>(hash.data(), hash.size()));
    }


    void HandleSetInitializationVector(const CommandPacket& packet) {
        BootloaderStatus status = core.SetInitializationVector(std::span<const uint8>(packet.data.data(), packet.length));

        // A new vector restarts the write stream, as an Erase does
        if (status == BootloaderStatus::Success) {
            hasLastWriteSequence = false;
            dataHasher.Reset();
        }

        SendResponse(status);
    }


    void HandleStart() {
        BootloaderStatus status = core.Start();
        if (status != BootloaderStatus::Success) {
            SendResponse(status);
            return;
        }

        // Answer first, jump in Process() once the response had time to leave
        SendResponse(BootloaderStatus::Success);
        core.ScheduleStart();
    }


    // Answers Busy and returns true while an erase runs: Reset, UnlockDevice and UserData do not run during an erase
    bool RefuseWhileBusy() {
        if (!core.IsBusy()) {
            return false;
        }

        SendResponse(BootloaderStatus::Busy);
        return true;
    }


    void HandleReset() {
        if (RefuseWhileBusy()) {
            return;
        }

        SendResponse(BootloaderStatus::Success);
        core.ScheduleReset();
    }


    void HandleGetStatus() {
        typename Core::ImageStatus image = core.Status();

        // Wire layout: state, 3 reserved bytes (always zero), bytesReceived
        struct StatusInfo {
            uint8 state;
            uint8 reserved[3];
            uint32 bytesReceived;
        } _APacked;

        StatusInfo status{};
        status.state = static_cast<uint8>(image.state);
        status.bytesReceived = image.bytesReceived;

        SendResponse(
            BootloaderStatus::Success,
            std::span<const uint8>(reinterpret_cast<const uint8*>(&status), sizeof(status))
        );
    }


    void HandleUnlockDevice(const CommandPacket& packet) {
        if (RefuseWhileBusy()) {
            return;
        }

        std::span<const uint8> password(packet.data.data(), packet.length);
        SendResponse(core.Unlock(password));
    }


    void HandleUserData(const CommandPacket& packet) {
        if (RefuseWhileBusy()) {
            return;
        }

        typename Core::UserDataResult result = core.UserData(std::span<const uint8>(packet.data.data(), packet.length));
        if (result.status != BootloaderStatus::Success) {
            SendResponse(result.status);
            return;
        }

        // Response too large
        if (result.data.size() > PacketDataMaxSize) {
            SendResponse(BootloaderStatus::Error);
            return;
        }

        // Success - send data back (empty for write operations is OK)
        SendResponse(BootloaderStatus::Success, result.data);
    }


    // Sends the erase's reply when the erase ends
    void RunEraseStep() {
        std::optional<BootloaderStatus> result = core.EraseStep();
        if (!result.has_value()) {
            return;
        }

        if (*result == BootloaderStatus::Success) {
            currentSequence = eraseSequence;
            SendResponse(BootloaderStatus::Success);
            return;
        }

        SendError(eraseSequence, *result);
    }


    // Returns true when the response was sent or queued, false when it was dropped
    bool SendResponse(BootloaderStatus status, std::span<const uint8> data = {}) {
        // One pending response at a time; the flow in Process() makes this unreachable
        if (hasPendingResponse || data.size() > PacketDataMaxSize) {
            return false;
        }

        ResponsePacket response{};
        response.sequence = currentSequence;
        response.status = status;
        response.length = static_cast<uint8>(data.size());

        if (!data.empty()) {
            std::copy(data.begin(), data.end(), response.data.begin());
        }

        size_t packetSize = offsetof(ResponsePacket, data) + response.length;
        ResultStatus sendStatus = communication.SendData(std::span<const uint8>(
            reinterpret_cast<const uint8*>(&response),
            packetSize
        ));

        if (sendStatus == ResultStatus::ok) {
            return true;
        }

        // Transport busy: keep the response and send it from Process()
        if (sendStatus == ResultStatus::busy) {
            pendingResponse = response;
            pendingResponseSize = packetSize;
            hasPendingResponse = true;
            return true;
        }

        return false;
    }


    // Sends the pending response once the transport is ready. A busy transport keeps it, any other result drops it
    void FlushPendingResponse() {
        if (!hasPendingResponse || !communication.IsReadyToSend()) {
            return;
        }

        ResultStatus sendStatus = communication.SendData(std::span<const uint8>(
            reinterpret_cast<const uint8*>(&pendingResponse),
            pendingResponseSize
        ));

        if (sendStatus == ResultStatus::busy) {
            return;
        }

        // Sent: a queued Read moves the position now. Dropped (other error): the host asks again
        if (sendStatus == ResultStatus::ok) {
            readPosition += pendingReadAdvance;
        }

        hasPendingResponse = false;
        pendingReadAdvance = 0;
    }


    void SendError(uint8 sequence, BootloaderStatus status) {
        currentSequence = sequence;
        SendResponse(status);
    }
};
