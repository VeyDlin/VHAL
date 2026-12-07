#pragma once
#include <VHAL.h>
#include <Utilities/Callback/Function.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Time/Ticks.h>
#include <Utilities/Checksum/CRC/Preset/Crc32IsoHdlc.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <optional>
#include <span>


// The image work of the bootloader, with no wire format: the region and its addresses, the protection rules, the state, the stepped
// erase, the write stream (decryption, aligned flash writes), Finalize and the CRC check, Read at an offset, the fields of GetInfo
// and GetStatus, Unlock, the user data handler, the version, and the scheduled Start and Reset.
// Every operation returns what the host is to be told, and a transport maps it to its replies. PacketProtocol is the packet one.
template<size_t AccumBufferSize = 512>
class ImageCore {
public:
    // Status answered to the host; the wire values are kept
    enum class BootloaderStatus : uint8 {
        Success = 0x00,          // Command executed successfully
        Error = 0x01,            // General execution error
        InvalidCommand = 0x02,   // Unknown command
        InvalidParameters = 0x03,// Invalid command parameters
        Busy = 0x04,             // Device is busy
        NotReady = 0x05,         // Device not ready
        Protected = 0x06,        // Memory protected from write/read
        CryptoError = 0x07,      // Encryption/decryption error
        AccessDenied = 0x08,     // Access denied (RDP Level 2 or other protection)
        EndOfData = 0x09,        // No more data to read (for READ command)
        ChecksumMismatch = 0x0A  // Image in flash does not match the checksum sent by the host
    };

    // Simplified firmware header - only CRC32 and size
    // PURPOSE: minimal structure for firmware validation
    // LOCATION: the last 8 bytes of the application region (GetFirmwareHeaderAddress())
    // LOGIC: crc32 and size cover the image that starts at the region start; if size is correct and CRC32 matches - firmware is valid
    struct FirmwareHeader {
        uint32 crc32;        // CRC32 checksum of the image, counted from the region start
        uint32 size;         // Image size in bytes (the header itself is not included)
    } _APacked;

    // User data handler function type
    // Parameters: operation (0=read, 1=write), dataType, data
    // Returns: for read - data to send back, for write - success status
    using UserDataHandler = Callback::Function<std::span<const uint8>(uint8 operation, uint8 dataType, std::span<const uint8> data)>;

    // Values are sent to the host in GetStatus, do not renumber
    // Receiving and Error are not used by the state machine any more, kept for wire compatibility
    enum class State : uint8 {
        Idle = 0,       // Waiting for commands
        Receiving = 1,  // Kept for wire compatibility
        Processing = 2, // Processing command (erase in progress, write in progress)
        Error = 3       // Kept for wire compatibility
    };

    // What Read answers. On Success, data is a view into the caller's buffer and bytesRead is how far the image is read
    struct ReadResult {
        BootloaderStatus status = BootloaderStatus::Success;
        std::span<const uint8> data;
        uint32 bytesRead = 0;
    };

    // What UserData answers. On Success, data is what the handler returned
    struct UserDataResult {
        BootloaderStatus status = BootloaderStatus::Success;
        std::span<const uint8> data;
    };

    // The fields of GetInfo. The transport's packet limits are not here: they are the transport's
    struct ImageInfo {
        uint64 bootloaderVersion = 0;
        uint32 memoryStart = 0;
        uint32 memorySize = 0;
        uint8 protectionLevel = 255;  // RDP level: 0 = Level0, 1 = Level1, 2 = Level2, 255 = Unknown
        uint8 accessDenied = 0;       // Access status: 0 = allowed, 1 = denied
        uint8 cipher = 0;             // 0 = none/unknown, 1 = AES-ECB, 2 = AES-CBC, 3 = AES-CTR
    };

    // The fields of GetStatus
    struct ImageStatus {
        State state = State::Idle;
        uint32 bytesReceived = 0;
    };

    // Verify the image in flash with its header when Start is asked (a Start that fails the check is refused)
    bool checkFirmware = true;

    // Finalize must carry the expected FirmwareHeader. false allows legacy hosts that send an empty payload
    bool requireFinalizeChecksum = true;

    // Erase/Write/Finalize while read-out protection is active (IsMemoryProtected(), e.g. RDP Level 1).
    // Off by default: the images are not authenticated (the AES modes encrypt but do not authenticate), so anyone on
    // the transport could install code that reads out the rest of the flash, including the bootloader and its keys.
    // Enable only when the images are authenticated, for example by a signature checked in OnFinalizeFirmware().
    bool allowUpdatesWhenReadProtected = false;

protected:
    // Outcome of ProcessAccumulatedData(), decides between CryptoError and Error
    enum class ProcessResult : uint8 {
        Success,
        CryptoError,
        Error
    };

    // State for the stepped erase
    struct AsyncOperation {
        enum Type {
            None,
            Erasing
        } type = None;

        uint32 address = 0;       // Current address
        uint32 targetAddress = 0; // Target address
        uint32 size = 0;          // Total operation size
        uint32 processed = 0;     // How much already processed
        uint32 iteration = 0;     // Iteration number
    };

    // Buffer for accumulating Write data
    std::array<uint8, AccumBufferSize> accumulationBuffer;
    size_t accumulatedSize = 0;

    // Position for writing firmware data
    uint32 writePosition = 0;

    // Current state
    State state = State::Idle;

    AsyncOperation asyncOp;

    // Firmware parameters
    uint32 bytesReceived = 0;   // Number of bytes received (before decryption)
    uint32 bytesWritten = 0;    // Number of bytes actually written (after decryption)

    // Write stream state
    bool writeStreamFailed = false;                              // A Write failed, every Write answers writeStreamError until the stream restarts
    BootloaderStatus writeStreamError = BootloaderStatus::Error; // Status answered while writeStreamFailed is set

    // Start is answered first and executed after the response had time to leave (0 = no start scheduled)
    uint64 startTime = 0;
    static constexpr uint32 responseFlushDelayMs = 150;

    // Reset
    uint64 resetTime = 0;

    // User data handler
    UserDataHandler userDataHandler;

    // Bootloader version
    uint64 bootloaderVersionValue = 0x00010000;

    // Not deleted through this base: the loaders are concrete classes, and nothing owns a core through a pointer to it
    ~ImageCore() = default;


public:
    ImageCore() = default;


    // Set user data handler
    void SetUserDataHandler(UserDataHandler handler) {
        userDataHandler = handler;
    }


    // Set bootloader version
    void SetBootloaderVersion(uint64 version) {
        bootloaderVersionValue = version;
    }


    // First part of the initialization: the early hook, the boot request and the start of the application, and the access level.
    // The transport is started by the caller after it; a status other than ok stops the initialization
    ResultStatus PrepareInitialization() {
        ResultStatus earlyStatus = OnBeforeInitialize();
        if (earlyStatus != ResultStatus::ok) {
            return earlyStatus;
        }

        // Check if we need to enter bootloader mode
        if (!OnCheckBootloaderRequest()) {
            // User doesn't want to enter bootloader
            // Try to start the application
            if (StartApplication()) {
                // Application started, should not return here
                return ResultStatus::error;
            }
            // If application didn't start, continue with bootloader
        }

        // When the access level forbids flash changes (e.g. RDP Level 2) the bootloader does not start its transport
        return OnCheckAccessLevel();
    }


    // Last part of the initialization, once the transport is up
    ResultStatus CompleteInitialization() {
        state = State::Idle;
        return OnInitialize();
    }


    // True while the stepped erase runs; Write, Read, Finalize, Start and the erase itself answer Busy then
    bool IsBusy() const {
        return state == State::Processing || asyncOp.type != AsyncOperation::None;
    }


    // Starts the stepped erase of the whole region. Success means the erase runs: its reply is sent when EraseStep() ends it
    BootloaderStatus BeginErase() {
        if (IsBusy()) {
            return BootloaderStatus::Busy;
        }

        BootloaderStatus refusal = ImageChangeGate();
        if (refusal != BootloaderStatus::Success) {
            return refusal;
        }

        // No parameters needed - always erase entire firmware area
        asyncOp.type = AsyncOperation::Erasing;
        asyncOp.address = GetMemoryStartAddress();
        asyncOp.size = GetMemorySize();
        asyncOp.targetAddress = asyncOp.address + asyncOp.size;
        asyncOp.processed = 0;
        asyncOp.iteration = 0;

        // A new image starts: the write stream restarts
        ResetWriteStream();

        state = State::Processing;
        return BootloaderStatus::Success;
    }


    // One step of the erase started by BeginErase(). Returns nothing while the erase goes on, and the status that ends it:
    // Success when the region is erased, Error when a step fails
    std::optional<BootloaderStatus> EraseStep() {
        if (asyncOp.type == AsyncOperation::None) {
            return std::nullopt;
        }

        uint32 bytesErased = 0;
        ResultStatus status = OnEraseIteration(
            asyncOp.address + asyncOp.processed,
            asyncOp.targetAddress,
            asyncOp.iteration,
            bytesErased
        );

        if (status == ResultStatus::ok) {
            asyncOp.type = AsyncOperation::None;
            state = State::Idle;
            return BootloaderStatus::Success;
        }

        // Any status other than ok and inProgress stops the erase
        if (status != ResultStatus::inProgress) {
            asyncOp.type = AsyncOperation::None;
            state = State::Idle;
            return BootloaderStatus::Error;
        }

        // Still in progress: the next call continues
        asyncOp.processed += bytesErased;
        asyncOp.iteration++;
        return std::nullopt;
    }


    // The checks of a Write of 'size' bytes that come before its data is looked at: Busy during an erase, the access level and
    // read-out protection, and an empty write. Success when the write may go on
    BootloaderStatus WriteGate(size_t size) {
        if (IsBusy()) {
            return BootloaderStatus::Busy;
        }

        BootloaderStatus refusal = ImageChangeGate();
        if (refusal != BootloaderStatus::Success) {
            return refusal;
        }

        if (size == 0) {
            return BootloaderStatus::InvalidParameters;
        }

        return BootloaderStatus::Success;
    }


    // Writes data into the image: decrypted by the loader and written to flash in aligned units, the rest kept for the next write.
    // The checks of WriteGate() apply to it too, so the caller may ask WriteGate() first and answer its refusal before a retry check
    BootloaderStatus Write(std::span<const uint8> data) {
        BootloaderStatus gate = WriteGate(data.size());
        if (gate != BootloaderStatus::Success) {
            return gate;
        }

        return WriteUnchecked(data);
    }


    // True when WriteUnchecked() takes data of 'size' bytes into the stream: it is not failed, and the accumulator has room. A caller
    // that keeps the raw bytes beside the core (the packet protocol's hash) asks it before the write
    bool AcceptsWrite(size_t size) const {
        return !writeStreamFailed && accumulatedSize + size <= accumulationBuffer.size();
    }


    // Write after WriteGate(): the caller has run the gate for this data. PacketProtocol runs the gate itself, so that its own
    // checks (the retry of a sequence) come between the gate and the write, as they do on the wire
    BootloaderStatus WriteUnchecked(std::span<const uint8> data) {
        // After a failed Write every Write answers the same error until the stream restarts
        if (writeStreamFailed) {
            return writeStreamError;
        }

        // Check that we won't overflow the buffer
        if (accumulatedSize + data.size() > accumulationBuffer.size()) {
            return BootloaderStatus::InvalidParameters;
        }

        // Copy new data to accumulator
        std::copy(data.begin(), data.end(), accumulationBuffer.begin() + accumulatedSize);
        accumulatedSize += data.size();

        bytesReceived += static_cast<uint32>(data.size());

        // Process accumulated data
        state = State::Processing;
        ProcessResult result = ProcessAccumulatedData();
        state = State::Idle;

        if (result == ProcessResult::Success) {
            return BootloaderStatus::Success;
        }

        writeStreamFailed = true;
        accumulatedSize = 0;
        writeStreamError = (result == ProcessResult::CryptoError) ? BootloaderStatus::CryptoError : BootloaderStatus::Error;
        return writeStreamError;
    }


    // The checks of a Read that come before the offset is looked at: Busy during an erase, and Protected when the loader refuses
    // read-back or read-out protection is active. Success when the read may go on
    BootloaderStatus ReadGate() const {
        if (IsBusy()) {
            return BootloaderStatus::Busy;
        }

        // Read-back can be disabled by the inheritor (e.g. encrypted flash)
        if (!IsReadBackAllowed()) {
            return BootloaderStatus::Protected;
        }

        // Read-out protection (RDP)
        if (IsMemoryProtected()) {
            return BootloaderStatus::Protected;
        }

        return BootloaderStatus::Success;
    }


    // Reads the image from stream offset 'offset' into the front of 'destination', as many bytes as fit and as the image holds. The
    // loader encrypts the bytes for the host. EndOfData at or past the end of the written image
    ReadResult Read(uint32 offset, std::span<uint8> destination) {
        BootloaderStatus gate = ReadGate();
        if (gate != BootloaderStatus::Success) {
            return ReadResult{ .status = gate, .data = {}, .bytesRead = 0 };
        }

        return ReadUnchecked(offset, destination);
    }


    // Read after ReadGate(): the caller has run the gate. See WriteUnchecked()
    ReadResult ReadUnchecked(uint32 offset, std::span<uint8> destination) {
        if (offset >= bytesWritten) {
            return ReadResult{ .status = BootloaderStatus::EndOfData, .data = {}, .bytesRead = 0 };
        }

        uint32 bytesToRead = static_cast<uint32>(std::min<size_t>(destination.size(), bytesWritten - offset));
        std::span<uint8> target = destination.first(bytesToRead);

        if (OnReadMemory(GetApplicationStartAddress() + offset, target) != ResultStatus::ok) {
            return ReadResult{ .status = BootloaderStatus::Error, .data = {}, .bytesRead = 0 };
        }

        // Data in Flash is already decrypted, encrypt for transmission
        std::span<uint8> encrypted = OnEncryptData(target);

        if (encrypted.empty()) {
            return ReadResult{ .status = BootloaderStatus::CryptoError, .data = {}, .bytesRead = 0 };
        }

        if (encrypted.size() > destination.size()) {
            return ReadResult{ .status = BootloaderStatus::Error, .data = {}, .bytesRead = 0 };
        }

        if (encrypted.data() != destination.data()) {
            std::copy(encrypted.begin(), encrypted.end(), destination.begin());
        }

        return ReadResult{ .status = BootloaderStatus::Success, .data = destination.first(encrypted.size()), .bytesRead = bytesToRead };
    }


    // The checks of a Finalize that come before its header is looked at: Busy during an erase, the access level and read-out
    // protection, a failed write stream, and an incomplete cipher block (the image is truncated). Success when Finalize may go on
    BootloaderStatus FinalizeGate() {
        if (IsBusy()) {
            return BootloaderStatus::Busy;
        }

        BootloaderStatus refusal = ImageChangeGate();
        if (refusal != BootloaderStatus::Success) {
            return refusal;
        }

        // A failed write stream is never finalized
        if (writeStreamFailed) {
            return writeStreamError;
        }

        // An incomplete cipher block is still waiting for data: the image is truncated
        if (accumulatedSize != 0) {
            return BootloaderStatus::Error;
        }

        return BootloaderStatus::Success;
    }


    // Finalizes the image. 'expected' is the header the host sent (size and CRC32 of the plaintext image); without one the host
    // must be legacy, which requireFinalizeChecksum allows
    BootloaderStatus Finalize(std::optional<FirmwareHeader> expected) {
        BootloaderStatus gate = FinalizeGate();
        if (gate != BootloaderStatus::Success) {
            return gate;
        }

        return FinalizeUnchecked(expected);
    }


    // Finalize after FinalizeGate(): the caller has run the gate. See WriteUnchecked()
    BootloaderStatus FinalizeUnchecked(std::optional<FirmwareHeader> expected) {
        if (expected.has_value()) {
            if (expected->size != bytesWritten) {
                return BootloaderStatus::ChecksumMismatch;
            }

            std::optional<uint32> actualCrc = CalculateFirmwareCRC32(bytesWritten);
            if (!actualCrc.has_value() || *actualCrc != expected->crc32) {
                return BootloaderStatus::ChecksumMismatch;
            }
        } else if (requireFinalizeChecksum) {
            return BootloaderStatus::InvalidParameters;
        }

        ResultStatus status = OnFinalizeFirmware();
        if (status != ResultStatus::ok) {
            return BootloaderStatus::Error;
        }

        return BootloaderStatus::Success;
    }


    // Checks the image in flash against its header: Success when it is valid
    BootloaderStatus Verify() {
        if (!CheckFirmware()) {
            return BootloaderStatus::Error;
        }

        return BootloaderStatus::Success;
    }


    // Bytes of the image in flash, after decryption: what Read may return, and what Finalize's size and CRC cover
    uint32 WrittenBytes() const {
        return bytesWritten;
    }


    // Fails the write stream with status, as a failed write does: every later write answers it, and Finalize answers it too. A caller
    // whose write the gate refused uses it, so that the image is not finished from the parts it did take.
    void FailWriteStream(BootloaderStatus status) {
        writeStreamFailed = true;
        accumulatedSize = 0;
        writeStreamError = status;
    }


    ImageInfo Info() {
        ImageInfo info;
        info.bootloaderVersion = bootloaderVersionValue;
        info.memoryStart = GetMemoryStartAddress();
        info.memorySize = GetMemorySize();

        // Check access level and protection
        info.accessDenied = (OnCheckAccessLevel() == ResultStatus::accessError) ? 1 : 0;

        // Levels 0 to 2 are reported as they are, anything else as unknown
        std::optional<uint8> level = GetProtectionLevel();
        if (level.has_value() && *level <= 2) {
            info.protectionLevel = *level;
        }

        info.cipher = GetCipherId();
        return info;
    }


    ImageStatus Status() const {
        ImageStatus status;
        status.state = state;
        status.bytesReceived = bytesReceived;
        return status;
    }


    // The checks of a Start that come before the jump: Busy during an erase, and Error when checkFirmware is set and the image
    // is not valid. The jump itself is scheduled by ScheduleStart() once the answer has been sent
    BootloaderStatus Start() {
        if (IsBusy()) {
            return BootloaderStatus::Busy;
        }

        if (checkFirmware && !CheckFirmware()) {
            return BootloaderStatus::Error;
        }

        return BootloaderStatus::Success;
    }


    void ScheduleStart() {
        // The deadline is the tick plus the delay. Ticks has no form that sets a deadline, so the sum stays here.
        startTime = System::GetMs() + responseFlushDelayMs;
    }


    void ScheduleReset() {
        // The deadline is the tick plus the delay. Ticks has no form that sets a deadline, so the sum stays here.
        resetTime = System::GetMs() + responseFlushDelayMs;
    }


    // Runs the scheduled Start and Reset once they are due. The caller runs it only when no answer is waiting to be sent
    void RunScheduled() {
        if (startTime != 0 && Ticks::Reached(System::GetMs(), startTime)) {
            startTime = 0;
            OnStartApplication();
        }

        if (resetTime != 0 && Ticks::Exceeded(System::GetMs(), resetTime, uint64{0})) {
            System::Reset();
        }
    }


    // Removes read-out protection with the password (at least 16 bytes). An unprotected device answers Success with no check
    BootloaderStatus Unlock(std::span<const uint8> password) {
        if (!IsMemoryProtected()) {
            return BootloaderStatus::Success;
        }

        if (password.size() < minimumPasswordSize) {
            return BootloaderStatus::InvalidParameters;
        }

        ResultStatus status = OnUnlockDevice(password);
        if (status != ResultStatus::ok) {
            return BootloaderStatus::Error;
        }

        return BootloaderStatus::Success;
    }


    // Runs the user data handler on a UserData payload: operation (0 read, 1 write), data type, then the data of a write
    UserDataResult UserData(std::span<const uint8> payload) {
        // Check if handler is set
        if (!userDataHandler) {
            return UserDataResult{ .status = BootloaderStatus::InvalidCommand, .data = {} };
        }

        // Packet must contain at least operation and dataType
        if (payload.size() < 2) {
            return UserDataResult{ .status = BootloaderStatus::InvalidParameters, .data = {} };
        }

        uint8 operation = payload[0];  // 0=read, 1=write
        uint8 dataType = payload[1];   // data type identifier

        std::span<const uint8> inputData;
        if (operation == 1 && payload.size() > 2) {
            inputData = payload.subspan(2);
        }

        std::span<const uint8> result = userDataHandler(operation, dataType, inputData);

        // Read operation but no data returned - error. A write may return nothing
        if (result.empty() && operation == 0) {
            return UserDataResult{ .status = BootloaderStatus::Error, .data = {} };
        }

        return UserDataResult{ .status = BootloaderStatus::Success, .data = result };
    }


    // Sets the initialization vector of the next image. The loader decides what it means: a plain device has none
    BootloaderStatus SetInitializationVector(std::span<const uint8> initializationVector) {
        return OnSetInitializationVector(initializationVector);
    }


    // Restarts the write stream: the position, the counters, the accumulator. The loader restores its decryption state
    void ResetWriteStream() {
        writePosition = 0;
        bytesWritten = 0;
        bytesReceived = 0;
        accumulatedSize = 0;
        writeStreamFailed = false;
        writeStreamError = BootloaderStatus::Error;
        OnStreamReset();
    }


protected:
    // Hooks for inheritors

    virtual ResultStatus OnBeforeInitialize() { return ResultStatus::ok; }

    virtual ResultStatus OnCheckAccessLevel() { return ResultStatus::ok; }

    virtual ResultStatus OnInitialize() { return ResultStatus::ok; }

    virtual std::optional<uint8> GetProtectionLevel() const { return std::nullopt; }

    // Cipher reported by GetInfo: 0 = none/unknown, 1 = AES-ECB, 2 = AES-CBC, 3 = AES-CTR
    virtual uint8 GetCipherId() const { return 0; }

    // Initialization vector of the next image. Success means the write stream restarted. The default has no vector
    virtual BootloaderStatus OnSetInitializationVector(std::span<const uint8> /*initializationVector*/) {
        return BootloaderStatus::InvalidCommand;
    }

    virtual bool OnStartApplication() = 0;

    virtual bool OnCheckBootloaderRequest() const = 0;

    virtual uint32 GetMemoryStartAddress() const = 0;

    virtual uint32 GetMemorySize() const = 0;

    // End memory address (calculated automatically)
    virtual uint32 GetMemoryEndAddress() const {
        return GetMemoryStartAddress() + GetMemorySize();
    }

    // Start address of actual application code (header now at end of memory)
    virtual uint32 GetApplicationStartAddress() const {
        return GetMemoryStartAddress();
    }

    // Address where firmware header is located (at end of memory)
    virtual uint32 GetFirmwareHeaderAddress() const {
        return GetMemoryStartAddress() + GetMemorySize() - sizeof(FirmwareHeader);
    }

    // Read-out protection (RDP). Gates Read, Erase, Write, Finalize and UnlockDevice
    virtual bool IsMemoryProtected() const { return false; }

    // false refuses Read (answered Protected), e.g. when the flash content is encrypted
    virtual bool IsReadBackAllowed() const { return true; }

    // Required alignment of the write address and of every write but the last one
    virtual uint32 GetWriteAlignment() const { return 1; }

    // Called when the write stream is restarted (Erase, ResetWritePos, SetIV); inheritors restore their decryption state here
    virtual void OnStreamReset() { }

    virtual bool OnHasEnoughData(std::span<const uint8> buffer) const {
        return buffer.size() > 0;
    }

    virtual size_t OnGetRequiredBytes(std::span<const uint8> buffer) const {
        return buffer.size();
    }

    virtual std::span<uint8> OnEncryptData(std::span<uint8> data) {
        return data;  // Default without encryption
    }

    virtual std::span<uint8> OnDecryptData(std::span<uint8> data) {
        return data;  // Default without encryption
    }

    virtual ResultStatus OnWriteMemory(uint32 address, std::span<const uint8> data) = 0;

    virtual ResultStatus OnReadMemory(uint32 address, std::span<uint8> data) = 0;

    virtual ResultStatus OnEraseIteration(uint32 address, uint32 endAddress, uint32 iteration, uint32& bytesErased) = 0;

    // Hook for device unlocking (RDP removal)
    // password - password to check unlock rights
    virtual ResultStatus OnUnlockDevice(std::span<const uint8> /*password*/) {
        // Not supported by default
        return ResultStatus::notSupported;
    }

    // Protects the image changes: Erase, Write and Finalize are refused when the access level forbids them, or when read-out
    // protection is active and allowUpdatesWhenReadProtected is not set
    BootloaderStatus ImageChangeGate() {
        if (OnCheckAccessLevel() == ResultStatus::accessError) {
            return BootloaderStatus::AccessDenied;
        }

        if (!allowUpdatesWhenReadProtected && IsMemoryProtected()) {
            return BootloaderStatus::Protected;
        }

        return BootloaderStatus::Success;
    }

    // Starts the application when the image is valid (or checkFirmware is off)
    bool StartApplication() {
        if (checkFirmware && !CheckFirmware()) {
            return false;
        }

        return OnStartApplication();
    }

    bool CheckFirmware() const {
        // Read firmware header from end of memory
        FirmwareHeader header;
        uint8* headerPtr = reinterpret_cast<uint8*>(&header);

        // Use inheritor's high-level read method
        ResultStatus status = const_cast<ImageCore*>(this)->OnReadMemory(
            GetFirmwareHeaderAddress(),
            std::span<uint8>(headerPtr, sizeof(FirmwareHeader))
        );

        if (status != ResultStatus::ok) {
            return false;
        }

        // Check size - firmware can use all memory except header space at end
        if (header.size == 0 || header.size > GetMemorySize() - sizeof(FirmwareHeader)) {
            return false;
        }

        // The size range check above also rejects an erased header (size 0xFFFFFFFF)
        // CRC32 is the integrity check; CRC value 0 is a valid CRC
        std::optional<uint32> calculatedCrc = CalculateFirmwareCRC32(header.size);
        if (!calculatedCrc.has_value()) {
            return false;  // Read or range error while calculating the CRC
        }

        if (header.crc32 != *calculatedCrc) {
            return false;  // CRC32 doesn't match, corrupted or not set
        }

        return true;
    }

    virtual ResultStatus OnFinalizeFirmware() {
        // Only finalize if we actually wrote some data
        if (bytesWritten == 0) {
            return ResultStatus::error;
        }

        // CRC of the image as it is in flash, over the size written in this session
        std::optional<uint32> crc = CalculateFirmwareCRC32(bytesWritten);
        if (!crc.has_value()) {
            return ResultStatus::error;  // Read or range error
        }

        FirmwareHeader header{};
        header.size = bytesWritten;
        header.crc32 = *crc;

        // A repeated Finalize (lost response) finds the same header already in flash: do not program it again,
        // programming a non-erased word fails on flash such as STM32G0/G4
        std::array<uint8, sizeof(FirmwareHeader)> currentHeader{};
        if (OnReadMemory(GetFirmwareHeaderAddress(), currentHeader) == ResultStatus::ok &&
            std::memcmp(currentHeader.data(), &header, sizeof(FirmwareHeader)) == 0) {
            return ResultStatus::ok;
        }

        return OnWriteMemory(
            GetFirmwareHeaderAddress(),
            std::span<const uint8>(reinterpret_cast<const uint8*>(&header), sizeof(FirmwareHeader))
        );
    }

    // Memory range validation
    bool IsValidMemoryRange(uint32 address, uint32 size) const {
        if (size == 0) return false;
        if (address < GetMemoryStartAddress()) return false;
        if (address + size > GetMemoryEndAddress()) return false;
        if (address + size < address) return false; // Overflow check
        return true;
    }

    // CRC32 of the first 'size' bytes of the firmware in flash.
    // Returns std::nullopt on a size or read error; CRC value 0 is a valid result
    std::optional<uint32> CalculateFirmwareCRC32(uint32 size) const {
        if (size == 0) {
            return std::nullopt;
        }

        // PROTECTION: check that size doesn't exceed available memory
        uint32 maxFirmwareSize = GetMemorySize() - sizeof(FirmwareHeader);
        if (size > maxFirmwareSize) {
            return std::nullopt;
        }

        // Read firmware data in chunks and calculate CRC32
        const uint32 CHUNK_SIZE = 256;  // Read 256 bytes at a time
        std::array<uint8, CHUNK_SIZE> buffer;
        Checksum::Crc32IsoHdlc crc;
        uint32 firmwareStart = GetApplicationStartAddress();

        for (uint32 offset = 0; offset < size; offset += CHUNK_SIZE) {
            uint32 chunkSize = std::min(CHUNK_SIZE, size - offset);
            std::span<uint8> chunkSpan(buffer.data(), chunkSize);

            // PROTECTION: check read boundaries before calling OnReadMemory
            uint32 readAddress = firmwareStart + offset;
            if (!IsValidMemoryRange(readAddress, chunkSize)) {
                return std::nullopt;  // Attempted read beyond memory boundaries
            }

            ResultStatus readStatus = const_cast<ImageCore*>(this)->OnReadMemory(
                readAddress, chunkSpan
            );

            if (readStatus != ResultStatus::ok) {
                return std::nullopt;  // Read error
            }

            crc.Add(chunkSpan);
        }

        return crc.Get();
    }

    // Process accumulated data: decrypt and write every complete block, keep the unused tail
    ProcessResult ProcessAccumulatedData() {
        size_t processedBytes = 0;

        while (processedBytes < accumulatedSize) {

            // Check if there's enough data for processing
            std::span<const uint8> remainingData(
                accumulationBuffer.data() + processedBytes,
                accumulatedSize - processedBytes
            );

            if (!OnHasEnoughData(remainingData)) {
                // Not enough data, shift remainder to beginning of buffer
                break;
            }

            // Determine how many bytes to process
            size_t bytesToProcess = OnGetRequiredBytes(remainingData);
            if (bytesToProcess == 0 || bytesToProcess > remainingData.size()) {
                // Error in inheritor logic
                return ProcessResult::Error;
            }

            // Prepare data for decryption
            std::span<uint8> dataToDecrypt(
                accumulationBuffer.data() + processedBytes,
                bytesToProcess
            );

            // Decrypt (may return different size)
            std::span<uint8> decryptedData = OnDecryptData(dataToDecrypt);

            // Check that decryption was successful
            if (decryptedData.empty()) {
                // Decryption error - this is critical error
                return ProcessResult::CryptoError;
            }

            // Calculate write address from current stream position
            uint32 writeAddress = GetApplicationStartAddress() + writePosition;

            // Check address validity for writing
            if (!IsValidMemoryRange(writeAddress, decryptedData.size())) {
                return ProcessResult::Error;
            }

            // Every write must start aligned: only the final chunk of an image may be unaligned
            uint32 alignment = std::max<uint32>(GetWriteAlignment(), 1);
            if (writePosition % alignment != 0) {
                return ProcessResult::Error;
            }

            // The firmware header at the end of the region is reserved (uint64 cannot overflow here)
            uint64 writeEnd = static_cast<uint64>(writeAddress) + decryptedData.size();
            if (writeEnd > GetFirmwareHeaderAddress()) {
                return ProcessResult::Error;
            }

            ResultStatus status = OnWriteMemory(writeAddress, decryptedData);
            if (status != ResultStatus::ok) {
                return ProcessResult::Error;
            }

            bytesWritten += static_cast<uint32>(decryptedData.size());  // Real data (after decryption)
            writePosition += static_cast<uint32>(decryptedData.size());  // Update position for next write
            processedBytes += bytesToProcess;
        }

        // Shift unused data to beginning of buffer
        if (processedBytes < accumulatedSize) {
            size_t remainingBytes = accumulatedSize - processedBytes;
            std::copy(accumulationBuffer.begin() + processedBytes,
                     accumulationBuffer.begin() + accumulatedSize,
                     accumulationBuffer.begin());
            accumulatedSize = remainingBytes;
        } else {
            accumulatedSize = 0;
        }

        return ProcessResult::Success;
    }


private:
    // A password shorter than this is refused by Unlock
    static constexpr size_t minimumPasswordSize = 16;
};
