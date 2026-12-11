# Bootloader

Extensible firmware bootloader framework with command protocol, Flash memory support, optional AES encryption, and pluggable communication transports.

Citations of the old nRF8001 driver (`nRF8001.h`, `BLE*.h`, `utility/...`) and of `NRF8001Communication.h` refer to them as they were at commit d693b65, before they were removed.

## Table of Contents

- [Architecture](#architecture)
- [Quick Start](#quick-start)
- [ICommunication -- Communication Interface](#icommunication----communication-interface)
- [ImageCore -- Image Work](#imagecore----image-work)
- [PacketProtocol -- Wire Protocol](#packetprotocol----wire-protocol)
  - [Commands](#commands)
  - [Packet Format](#packet-format)
  - [Firmware Header](#firmware-header)
  - [States](#states)
  - [Write Stream](#write-stream)
  - [Timing and Transport](#timing-and-transport)
  - [Virtual Methods to Implement](#virtual-methods-to-implement)
- [FLASHBootloader -- Flash Memory Bootloader](#flashbootloader----flash-memory-bootloader)
- [AESFLASHBootloader -- Encrypted Bootloader](#aesflashbootloader----encrypted-bootloader)
- [Host Tool (vboot)](#host-tool-vboot)
- [BLECommunication -- BLE Transport](#blecommunication----ble-transport)
- [USBCommunication -- USB Transport](#usbcommunication----usb-transport)
- [On VUB](#on-vub)
- [Firmware Update Workflow](#firmware-update-workflow)
  - [Retrying after a lost response](#retrying-after-a-lost-response)
- [Host Tests](#host-tests)
- [Size](#size)
- [API Reference](#api-reference)

## Architecture

The library follows a layered design:

```
+--------------------------+
|   Your Concrete Class    |  <-- Implements platform-specific logic
+--------------------------+
|   Your Concrete Class    |  <-- Implements platform-specific logic
+--------------------------+
| AESFLASHBootloader (opt) |  <-- Adds AES encryption layer
+--------------------------+
|    FLASHBootloader       |  <-- Flash read/write/erase via AFLASH adapter
+--------------------------+
|       ImageCore          |  <-- Image work: write stream, erase, hash, header. No wire format
+--------------------------+
|     PacketProtocol       |  <-- Wire protocol: packets, sequence dedupe, replies, state
+--------------------------+
|    ICommunication        |  <-- Pluggable transport (UART, BLE, USB, etc.)
+--------------------------+
```

`ImageCore` is the image work. `PacketProtocol` drives an `ImageCore` over an `ICommunication`, so one loader can be carried over any transport. Inheritors of the loaders only implement platform-specific operations, and the application builds the protocol over the loader and the transport.

## Quick Start

```cpp
#include <Utilities/Bootloader/Loader/FLASHBootloader.h>
#include <Utilities/Bootloader/PacketProtocol.h>

// 1. Implement a communication transport
class UARTCommunication : public ICommunication {
    AUART& uart;
    DataReceivedCallback callback;
public:
    UARTCommunication(AUART& u) : uart(u) {}

    ResultStatus Initialize() override { return uart.Initialize(); }
    ResultStatus SendData(std::span<const uint8> data) override {
        return uart.Send(data.data(), data.size());
    }
    bool IsReadyToSend() const override { return true; }
    bool IsConnected() const override { return true; }
    void SetDataReceivedCallback(DataReceivedCallback cb) override { callback = cb; }
    size_t GetMaxPacketSize() const override { return 240; }
};

// 2. Implement a concrete loader. It has no transport: the flash and the region only
class MyBootloader : public FLASHBootloader<> {
public:
    MyBootloader(AFLASH& flash)
        : FLASHBootloader(flash, 0x08020000, 0x60000) {}

protected:
    bool OnCheckBootloaderRequest() const override {
        // Enter bootloader if button is pressed
        return GPIO_ReadPin(BOOT_BUTTON) == 0;
    }

    bool OnStartApplication() override {
        uint32 appAddr = GetMemoryStartAddress();
        uint32 sp = *reinterpret_cast<uint32*>(appAddr);
        uint32 entry = *reinterpret_cast<uint32*>(appAddr + 4);
        SCB->VTOR = appAddr;
        __set_MSP(sp);
        reinterpret_cast<void(*)()>(entry)();
        return true;
    }

    ResultStatus OnEraseIteration(
        uint32 address, uint32 endAddress,
        uint32 iteration, uint32& bytesErased
    ) override {
        uint32 sector = GetSectorFromAddress(address);
        uint32 sectorSize = GetSectorSize(sector);
        flashAdapter.SectorErase(sector);
        bytesErased = sectorSize;
        return (address + sectorSize >= endAddress) ? ResultStatus::ok : ResultStatus::inProgress;
    }
};

// 3. Wire everything together: the loader, then the protocol over the loader and the transport
UARTCommunication uart(uartAdapter);
MyBootloader bootloader(flashAdapter);
PacketProtocol<MyBootloader> protocol(uart, bootloader);

int main() {
    protocol.Initialize();
    while (true) {
        protocol.Process();
    }
}
```

## ICommunication -- Communication Interface

Abstract interface for plugging in any transport layer (UART, BLE, USB, SPI).

```cpp
class ICommunication {
public:
    using DataReceivedCallback = Callback::Function<void(std::span<const uint8>)>;

    virtual ResultStatus Initialize() = 0;
    virtual ResultStatus SendData(std::span<const uint8> data) = 0;
    virtual bool IsReadyToSend() const = 0;
    virtual bool IsConnected() const = 0;
    virtual void SetDataReceivedCallback(DataReceivedCallback callback) = 0;
    virtual size_t GetMaxPacketSize() const = 0;
    virtual void Process() {}  // Default no-op; override for polling transports
};
```

Key contract:
- `Process()` must be non-blocking (< 10 ms).
- `DataReceivedCallback` should only be called with valid, CRC-checked data, from the same context as `Process()`.
- An empty span passed to the callback means "the transport lost framing (reconnect, or a message it could not complete)". The bootloader then drops its partial input and the pending response. It does not abort an erase or change the write stream, so a transport may call it on every disconnect and whenever it gives up on a message (see [Framing and transport rules](#framing-and-transport-rules)).
- `SendData()` returns `ResultStatus::ok` when the data was sent, `ResultStatus::busy` when the transport cannot take it yet (the bootloader keeps the response and retries once `IsReadyToSend()` is true), `ResultStatus::notReady` when not connected, and any other status when the data was dropped.
- `GetMaxPacketSize()` returns payload size without protocol overhead.

## PacketProtocol -- Wire Protocol

Template class that carries the bootloader protocol over an `ICommunication`. It parses the packets, answers retries from the sequence, keeps the pending reply, and drives an `ImageCore` (the loader) for the work. The application builds it over the loader and the transport.

```cpp
template<typename Core, size_t RxBufferSize = 1024, size_t PacketDataMaxSize = 240>
class PacketProtocol;
```

| Template Parameter | Default | Description |
|-|-|-|
| `Core` | (none) | The loader or `ImageCore<AccumBufferSize>` the protocol drives |
| `RxBufferSize` | 1024 | Receive ring buffer size |
| `PacketDataMaxSize` | 240 | Maximum data payload per packet |

The write accumulation buffer (`AccumBufferSize`, default 512) belongs to the loader, see [ImageCore](#imagecore----image-work).

### Commands

| Command | Code | Description |
|-|-|-|
| `Ping` | `0x01` | Connection check |
| `GetInfo` | `0x02` | Returns device info (version, memory layout, protection, access, largest packet data size, cipher). Layout in [GetInfo Response](#getinfo-response) |
| `Erase` | `0x10` | Erases entire firmware area (async). Restarts the write stream (see [Write Stream](#write-stream)) |
| `Write` | `0x11` | Streams firmware data (auto-increments write position). Retries with the same sequence are answered without writing twice |
| `Read` | `0x12` | Reads firmware data back. Payload length 0: streaming form (auto-increments read position, only once the response has been sent). Payload length 4: optional little-endian `uint32` offset, retry-safe, does not move the read position (see [Read at an offset](#read-at-an-offset)). Any other length answers `InvalidParameters`. Refused with `Protected` in AES mode and under read-out protection |
| `Verify` | `0x13` | Validates firmware CRC32 against the stored header |
| `Finalize` | `0x14` | Checks the image against the expected `FirmwareHeader` sent by the host, then writes the header. Payload: 8 bytes (crc32, size, little-endian). Repeating it after a lost response answers `Success` without rewriting the header when the same header is already stored |
| `ResetWritePos` | `0x15` | Restarts the write stream at position 0 |
| `ResetReadPos` | `0x16` | Resets read position to 0 |
| `GetHash` | `0x17` | Returns SHA256 hash of all raw data sent so far (ciphertext in AES mode) |
| `SetIV` | `0x18` | Sets the 16-byte IV (initial counter) of the next image. AES CBC and CTR only, see [Setting the IV](#setting-the-iv-setiv) |
| `Start` | `0x20` | Answers `Success`, then launches the application about 150 ms later so the response is sent first. Answers `Error` when `checkFirmware` finds no valid image, and `Busy` while an erase is running |
| `Reset` | `0x21` | Answers `Success`, then resets the device about 150 ms later |
| `GetStatus` | `0x30` | Returns current state and bytes received (see [API Reference](#api-reference)) |
| `UnlockDevice` | `0x40` | Removes read protection (requires password; implemented by the inheritor, see `UnlockWithPassword`) |
| `UserData` | `0x50` | Custom read/write data handler |

### Packet Format

**Command packet** (host to device):

| Field | Size | Value |
|-|-|-|
| `header` | 1 | `0xAA` |
| `sequence` | 1 | Packet sequence number |
| `command` | 1 | Command code |
| `length` | 1 | Data length |
| `data` | 0..240 | Command-specific payload |

A packet with `length` greater than `PacketDataMaxSize` is invalid. The bootloader drops only the `0xAA` byte, answers `InvalidParameters` with the sequence from the packet, and resynchronises on the next `0xAA`. It never copies more than `4 + PacketDataMaxSize` bytes.

**Response packet** (device to host):

| Field | Size | Value |
|-|-|-|
| `header` | 1 | `0xBB` |
| `sequence` | 1 | Echo of request sequence |
| `status` | 1 | `BootloaderStatus` code |
| `length` | 1 | Data length |
| `data` | 0..240 | Response payload |

### Response Statuses

| Status | Code | Meaning |
|-|-|-|
| `Success` | `0x00` | OK |
| `Error` | `0x01` | General error (for example: erase failed, flash write failed, unaligned write, image not aligned to a cipher block at Finalize) |
| `InvalidCommand` | `0x02` | Unknown command |
| `InvalidParameters` | `0x03` | Bad parameters (bad length, accumulator overflow, wrong Finalize payload) |
| `Busy` | `0x04` | Device busy (an erase is running) |
| `NotReady` | `0x05` | Not ready |
| `Protected` | `0x06` | Memory protected: `Read` under read-out protection (RDP Level 1) or in AES mode; `Erase`, `Write` and `Finalize` under read-out protection unless `allowUpdatesWhenReadProtected` is set |
| `CryptoError` | `0x07` | Decryption failure (the decryption hook returned no data) |
| `AccessDenied` | `0x08` | Refused by the access policy (`OnCheckAccessLevel()` returns `accessError`) |
| `EndOfData` | `0x09` | No more data to read |
| `ChecksumMismatch` | `0x0A` | Image in flash does not match the checksum sent by the host at Finalize. The header is not written |

### Firmware Header

Stored at the **end** of the firmware memory region (`startAddress + memorySize - 8`):

```cpp
struct FirmwareHeader {
    uint32 crc32;   // CRC32 of the first `size` bytes of firmware (plaintext in AES mode)
    uint32 size;    // Firmware size in bytes
};
```

The host sends the same 8-byte layout (little-endian `crc32`, then `size`) as the `Finalize` payload. The device checks it against the image before writing the header (see [Firmware Update Workflow](#firmware-update-workflow)). `Start` and `Verify` use the stored header to decide whether the image is valid.

### States

`State` values are sent on the wire by `GetStatus`, so they are fixed:

| State | Value | Description |
|-|-|-|
| `Idle` | `0` | Waiting for commands |
| `Receiving` | `1` | Kept for wire compatibility; not entered by the current firmware |
| `Processing` | `2` | Executing an erase (sends `Busy` to new requests) |
| `Error` | `3` | Kept for wire compatibility; not entered by the current firmware. A failed Write is reported through the write stream (see [Write Stream](#write-stream)) |

### Write Stream

The firmware image is streamed with `Write` commands. The bootloader keeps the stream state (write position, bytes received, the hasher, and the decryption state in AES mode). The stream is restarted by `Erase` and `ResetWritePos`, which both reset it to position 0 and clear the failure state. `Erase` also resets the read position.

- **Duplicate Write.** A `Write` whose sequence equals the sequence of the last accepted `Write` is answered with the status that Write produced. No data is touched. A host can therefore retry a `Write` after a lost response without writing the data twice.
- **Write failure.** When a Write fails (flash write error, decryption failure, or misaligned data), the bootloader answers the error and enters the failed stream state. Every later `Write` then answers the same error, including retries with the same sequence. Only `Erase` or `ResetWritePos` clears this state.
- **Finalize and the failure state.** `Finalize` answers the stored write error if the stream failed. It also answers `Error` when an incomplete cipher block is still waiting (for example an AES image whose length is not a multiple of 16), because the image is truncated.
- **Write alignment.** Only the final chunk of an image may be shorter than the write alignment (`GetWriteAlignment()`). Any write after a short chunk is refused with `Error`. Writes must end at or before the firmware header at the end of the region (`GetFirmwareHeaderAddress()`).

### Read at an Offset

`Read` has two forms, chosen by the payload length:

- **Length 0 (streaming).** Returns the next bytes from the read position and advances it once the response has been sent. This is the original behaviour. A lost response loses that data, so it is not retry-safe; use the offset form after a timeout.
- **Length 4 (offset).** The payload is a little-endian `uint32` offset into the stored image. The response carries `min(PacketDataMaxSize, bytesWritten - offset)` bytes from that offset, passed through `OnEncryptData()` like the streaming form. The read position is not touched, so the same request can be repeated and returns the same bytes. An offset at or beyond the bytes written answers `EndOfData`. The same refusals apply as for the streaming form (`Protected` in AES mode and under read-out protection).

A host can therefore download the image in `240`-byte steps with offsets `0`, `240`, `480`, and so on, and repeat any step after a lost response.

### Timing and Transport

- **Partial packets.** `packetTimeoutMs` (public, default `10000`, `0` disables) bounds how long an incomplete packet may wait at the front of the receive buffer. The timer starts when the incomplete packet reaches the front, not from the last byte received, so steady traffic after a stale header does not keep it alive. When the timeout expires, the bootloader drops the `0xAA` byte and resynchronises. Set it longer than the transport needs for one full packet including its retries (CompactStreamingProtocol retries a fragment after 5 s).
- **Busy transport.** If the transport reports `busy`, the bootloader keeps one pending response and sends it from a later `Process()` once `IsReadyToSend()` is true. While a response is pending, the bootloader does not parse new packets, start an erase step, or perform a deferred Start or Reset. A second response while one is pending is dropped. A queued streaming `Read` (length 0) advances the read position only when its data is actually sent, so no data is skipped.
- **Start and Reset delay.** `Start` and `Reset` answer `Success` first. The bootloader then waits `150 ms` (an internal constant, `responseFlushDelayMs`) and performs the jump or reset from `Process()`, after the response has been flushed.
- **Empty-span callback.** An empty span from the transport means the transport lost framing (for example a reconnect, or an abandoned message). It clears partial input and drops the pending response, including a queued erase completion. It does not change the erase or the write stream, so an erase started before a reconnect still completes on the device. After a reconnect the host should re-query with `GetStatus` to learn the state of an erase.

## ImageCore -- Image Work

Template class that holds the image work: the write stream, the read, the erase, the hash, the firmware header, the scheduled start and reset. It has no wire format and no transport, so its public operations are the same for any protocol. `FLASHBootloader` and `AESFLASHBootloader` derive from it and implement its hooks.

```cpp
template<size_t AccumBufferSize = 512>
class ImageCore;
```

| Template Parameter | Default | Description |
|-|-|-|
| `AccumBufferSize` | 512 | Write data accumulation buffer |

The destructor is protected: the core is not deleted through a base pointer.

### Virtual Methods to Implement

**Required (pure virtual):**

| Method | Purpose |
|-|-|
| `OnCheckBootloaderRequest()` | Return `true` to enter bootloader, `false` to start app |
| `OnStartApplication()` | Jump to application (deinit peripherals, set VTOR, set MSP) |
| `GetMemoryStartAddress()` | Application memory start address |
| `GetMemorySize()` | Application memory size |
| `OnWriteMemory(addr, data)` | Write data to memory. Must accept the aligned prefix and the final short chunk; see `GetWriteAlignment()` |
| `OnReadMemory(addr, data)` | Read data from memory |
| `OnEraseIteration(addr, end, iter, &erased)` | Erase one sector/page per call. Return `ResultStatus::ok` when finished, `ResultStatus::inProgress` to continue. Any other status stops the erase with `Error` |

**Optional (with defaults):**

| Method | Default | Purpose |
|-|-|-|
| `OnBeforeInitialize()` | No-op | Early init (e.g., Flash setup). Return an error to make `Initialize()` fail (for example a wrong AES key size) |
| `OnCheckAccessLevel()` | Allow | Whether flash changes are allowed at all. When it returns an error, `Initialize()` returns that error before the transport starts (FLASHBootloader: RDP Level 2) |
| `OnInitialize()` | No-op | Post-check initialization |
| `GetProtectionLevel()` | `nullopt` | Return RDP level for `GetInfo` |
| `IsMemoryProtected()` | `false` | Read-out protection. Refuses `Read` and, unless `allowUpdatesWhenReadProtected` is set, `Erase`, `Write` and `Finalize`; `UnlockDevice` is needed only while it returns `true` |
| `IsReadBackAllowed()` | `true` | Return `false` to refuse `Read` with `Protected` (used by AES mode) |
| `GetWriteAlignment()` | `1` | Required alignment of write addresses and of all chunks except the last one (see [Write Stream](#write-stream)) |
| `OnStreamReset()` | No-op | Called when the write stream restarts (`Erase`, `ResetWritePos`). Restore per-image state such as a decryption chain |
| `OnSetInitializationVector(iv)` | `InvalidCommand` | Stores the IV of the next image for the `SetIV` command. `AESFLASHBootloader` overrides it. Returns `Success` when the write stream restarted |
| `GetCipherId()` | `0` | Cipher reported in the `cipher` byte of `GetInfo`: `0` none/unknown, `1` AES-ECB, `2` AES-CBC, `3` AES-CTR. AESFLASHBootloader overrides it |
| `OnEncryptData(data)` | Passthrough | Encrypt data for Read responses |
| `OnDecryptData(data)` | Passthrough | Decrypt data from Write commands. Return an empty span on failure |
| `OnHasEnoughData(buffer)` | `size > 0` | Check if buffer has enough for processing |
| `OnGetRequiredBytes(buffer)` | All | How many bytes to consume |
| `OnFinalizeFirmware()` | Write header | Create the header from `bytesWritten` (called after the host checksum check) |
| `OnUnlockDevice(password)` | Not supported | Remove read protection. Implement it with `UnlockWithPassword` (FLASHBootloader); there is no default password |

### Public API

`PacketProtocol` (what the application calls):

```cpp
// Initializes the loader, then the transport, then the loader again. A status other than ok stops the bootloader
ResultStatus Initialize();

// Main loop -- call repeatedly. It also runs the transport's Process()
void Process();
```

`ImageCore` (on the loader, for the application's own setup and checks):

```cpp
// Register a handler for UserData commands
void SetUserDataHandler(UserDataHandler handler);

// Set bootloader version reported by GetInfo
void SetBootloaderVersion(uint64 version);

// True while an erase runs
bool IsBusy() const;
```

#### Public Knobs

The loader's knobs are `checkFirmware`, `requireFinalizeChecksum` and `allowUpdatesWhenReadProtected`. `packetTimeoutMs` is on the protocol.

| Member | Default | Description |
|-|-|-|
| `checkFirmware` | `true` | `Start` checks the stored firmware header first and answers `Error` when it is invalid |
| `packetTimeoutMs` | `10000` | Partial packet timeout in ms, measured per packet from when it reaches the front of the receive buffer; `0` disables it (see [Timing and Transport](#timing-and-transport)) |
| `requireFinalizeChecksum` | `true` | When `false`, `Finalize` with an empty payload is accepted and writes the header without a checksum check. Use only for legacy hosts that do not send the expected header |
| `allowUpdatesWhenReadProtected` | `false` | Allows `Erase`, `Write` and `Finalize` while read-out protection is active. Images are not authenticated (the AES modes encrypt but do not authenticate), so with this flag anyone on the transport can install code that reads out the rest of the flash, including the bootloader and its keys. Enable it only when the images are authenticated, for example by a signature checked in `OnFinalizeFirmware()` |

#### UserData Handler

```cpp
bootloader.SetUserDataHandler(
    [](uint8 operation, uint8 dataType, std::span<const uint8> data)
        -> std::span<const uint8>
    {
        if (operation == 0) {  // Read
            if (dataType == 0x01) return batteryLevel;
        } else {               // Write
            if (dataType == 0x02) saveConfig(data);
        }
        return {};
    }
);
```

## FLASHBootloader -- Flash Memory Bootloader

Extends `ImageCore` with `AFLASH` adapter integration. Provides concrete implementations of `OnWriteMemory`, `OnReadMemory`, `OnCheckAccessLevel`, `GetWriteAlignment`, and memory parameter methods. `OnUnlockDevice` has no default; an inheritor implements it, usually with `UnlockWithPassword`. The loader has no transport: build a `PacketProtocol` over it (see Quick Start).

```cpp
template<size_t AccumBufferSize = 512>
class FLASHBootloader : public ImageCore<AccumBufferSize>;
```

Constructor:

```cpp
FLASHBootloader(
    AFLASH& flash,
    uint32 startAddr,
    uint32 size,
    uint32 writeAlignment = 4
);
```

| Parameter | Description |
|-|-|
| `startAddr`, `size` | Firmware region. The last 8 bytes hold the `FirmwareHeader` |
| `writeAlignment` | Write granularity in bytes. Default `4`. `0` is treated as `1`. Must be a power of two up to `maxWriteAlignment` (8, the header size), and `startAddr` and `size` must be multiples of it; otherwise `Initialize()` fails with `invalidParameter`. Set it to the flash programming unit of the target (4 on STM32F4, 8 on STM32G0/G4) |

Write alignment:
- `OnWriteMemory` requires an aligned address. The aligned part of a chunk is written directly.
- The tail of a chunk that is shorter than `writeAlignment` is padded with `0xFF` and written as one unit. The adapter is never asked to read past the source data.
- Only the final chunk of an image may be unaligned. The host can send 240-byte packets and a short tail, for example `1001` bytes as four 240-byte packets and one 41-byte packet, with `writeAlignment = 4`.

**Still requires implementation of:**
- `OnCheckBootloaderRequest()`
- `OnStartApplication()`
- `OnEraseIteration(...)`

Protection levels from the Flash adapter are mapped automatically:
- `Level0` -- no protection, full access
- `Level1` -- read-out protection: `Read` answers `Protected`; `Erase`, `Write` and `Finalize` answer `Protected` unless `allowUpdatesWhenReadProtected` is set. Unlocking (`OnUnlockDevice`) removes the protection
- `Level2` -- flash changes are refused by policy: `Initialize()` returns `accessError` and the transport is not started

#### Unlocking Read-Out Protection

The `UnlockWithPassword` helper checks a password in constant time and then calls `flashAdapter.DisableReadProtection()`. There is no default password. The expected value must come from the application's own secure storage.

The protocol requires at least 16 password bytes (a shorter `UnlockDevice` answers `InvalidParameters`), and the helper requires the password to have exactly the size of the expected value. The example therefore uses a 16-byte `std::array`:

```cpp
class MyBootloader : public FLASHBootloader<> {
protected:
    ResultStatus OnUnlockDevice(std::span<const uint8> password) override {
        // 16 bytes is the minimum the protocol accepts; the value comes from secure storage
        static const std::array<uint8, 16> expectedPassword = { /* from secure storage */ };
        return UnlockWithPassword(password, expectedPassword);
    }
};
```

On STM32, removing read-out protection (RDP level 1 to 0) mass-erases the flash. The host must expect this after a successful unlock.

## AESFLASHBootloader -- Encrypted Bootloader

Adds transparent AES encryption/decryption to `FLASHBootloader`. Supports AES-128, AES-192, and AES-256 with ECB, CBC, and CTR modes.

```cpp
template<AESKeySize KeySize, size_t AccumBufferSize = 512>
class AESFLASHBootloader : public FLASHBootloader<AccumBufferSize>;
```

### Usage

```cpp
uint8 key[32] = { /* AES-256 key */ };
AES<AESKeySize::AES256>::IV iv = { /* initialization vector */ };

class MyEncryptedBootloader : public AESFLASHBootloader<AESKeySize::AES256> {
public:
    MyEncryptedBootloader(AFLASH& flash)
        : AESFLASHBootloader(flash, AESMode::CBC, key,
                             0x08020000, 0x60000, iv) {}

    // ... implement OnCheckBootloaderRequest, OnStartApplication, OnEraseIteration
};
```

The key is taken as `std::span<const uint8>`, so a raw array, a `std::array` or a span all work. When the argument has a static extent (a raw array or a `std::array`), a size mismatch with `KeySize` is a compile error. A dynamic span with the wrong size makes `Initialize()` fail with `invalidParameter`.

### Modes

| Mode | Chaining | Image length | Notes |
|-|-|-|-|
| `ECB` | None | Multiple of 16 bytes | Blocks are independent |
| `CBC` | Via `currentIV`; restarted by `Erase` and `ResetWritePos` | Multiple of 16 bytes | A partial final block makes `Finalize` answer `Error` |
| `CTR` | One continuous stream over the whole image | Any size | Standard AES-CTR, see below |

**CTR stream.** The keystream for byte `o` of the image (counted from 0 since the last `Erase` or `ResetWritePos`) is byte `o % 16` of `AES-ECB(IV + o / 16)`. The counter is a 128-bit big-endian integer with carry, the same convention as standard AES-CTR. A host that encrypts the whole image with one continuous AES-CTR stream and this IV produces data that the device decrypts correctly, in any packet sizes. The device does not call `SetIV` per chunk.

**CBC.** The chain is restarted by `Erase` and `ResetWritePos`, so a second upload in the same session (after `Erase`) decrypts correctly.

**Read-back.** Read-back is disabled in AES mode: `Read` answers `Protected`.

### Convenience Aliases

```cpp
using AES128FLASHBootloader = AESFLASHBootloader<AESKeySize::AES128>;
using AES192FLASHBootloader = AESFLASHBootloader<AESKeySize::AES192>;
using AES256FLASHBootloader = AESFLASHBootloader<AESKeySize::AES256>;

// With a custom write accumulation buffer
template<size_t AccumSize>
using AES128FLASHBootloaderCustom = AESFLASHBootloader<AESKeySize::AES128, AccumSize>;
```

### IV Management

```cpp
bootloader.SetIV(newIV);          // Set new IV; resets the CBC chain and the CTR stream offset
auto currentIV = bootloader.GetIV();
auto mode = bootloader.GetMode(); // AESMode::ECB / CBC / CTR
constexpr auto ks = MyEncryptedBootloader::GetKeySize();
```

The IV given to the constructor is only the default for the first image. A host should set a fresh IV for every image with the `SetIV` command (see below).

### Setting the IV (SetIV)

`SetIV` (`0x18`) carries the 16-byte IV of the next image as its payload (`length` = 16). The host sends it before `Erase`, so the erase and the whole upload belong to that IV.

| Case | Answer |
|-|-|
| Payload is 16 bytes, CBC or CTR mode, no erase running, change allowed | `Success`. The IV is stored, the write stream restarts, the CBC chain and the CTR offset start again |
| An erase is running | `Busy` |
| Access level forbids image changes (RDP Level 2) | `AccessDenied` |
| Read-out protection is active and `allowUpdatesWhenReadProtected` is not set | `Protected` |
| ECB mode (no IV) | `InvalidCommand` |
| Payload length is not 16 | `InvalidParameters` |

The IV is not secret: it is sent in the clear and stored in the device. Its purpose is uniqueness. In CTR mode the keystream is a function of the key and the IV only, so two images encrypted with the same IV and key use the same keystream, and the XOR of the two ciphertexts is the XOR of the two plaintexts. Choose a random IV for every image (the host tool generates one per package).

`SetIV` restarts the write stream the same way `ResetWritePos` does: the write position, the byte counters and the CTR offset go back to zero, and the CBC chain restarts from the new IV. Send `Erase` after it to clear the flash for the new image.

### Security Notes

- The destructor wipes `iv`, `currentIV` and the decryption buffer. AES does not wipe its round keys.
- Decryption errors return an empty span (never partial data). The write stream then fails with `CryptoError` (see [Write Stream](#write-stream)).
- ECB/CBC modes require data aligned to 16-byte blocks; CTR works with any size.
- For CBC, the IV chains across consecutive decrypt calls and restarts on `Erase` and `ResetWritePos`.

## Host Tool (vboot)

`.tool` in this folder holds `vboot`, a Node.js command-line tool for the host side: AES key files, firmware packages (`.vbp`, plain or encrypted, with a random IV per image), flashing over BLE, image conversion and factory images. It also has a device simulator built from these sources. The tool speaks the VUB stack (`vboot` 2.0.0); the simulator runs the VUB device by default, and its `--protocol packet` switch keeps the old packet protocol for the stage 6 migration. Full documentation: [vboot -- Bootloader Host Tool](/docs/Common/Utilities/Bootloader/.tool).

```
cd VHAL/Common/Utilities/Bootloader/.tool && npm install
node src/cli.ts key generate -o app.key
node src/cli.ts pack app.elf -o app.vbp --key app.key
node src/cli.ts flash app.vbp --start
```

`vboot flash` runs the workflow below, including the retry rules.

## BLECommunication -- BLE Transport

`ICommunication` implementation over the generic `BLEAdapter` (`Periphery/Adapter/BLEAdapter.h`). It works with any port of that adapter, such as `ABLE` on ESP32, and does not depend on a particular chip. It also serves the nRF8001 through `BLEAdapterNRF8001` (see [Usage with the nRF8001](#usage-with-the-nrf8001)), and it keeps the wire format of the removed `NRF8001Communication`: the same clients talk to either one.

```cpp
template<size_t MaxPacketCount = 4, size_t RxQueuePackets = 16>
class BLECommunication : public ICommunication;
```

Header: `#include <Utilities/Bootloader/Communication/BLECommunication.h>`

### Usage

```cpp
static ABLE bleAdapter;
static BLECommunication<> bleCom(bleAdapter);

bleCom.RegisterService();                       // 1. GATT table, before the radio starts
bleAdapter.SetParameters({ .deviceName = "MyDevice" });   // 2. radio starts
BLEAdapter::AdvertisingConfig advertising;
bleCom.StartAdvertising(advertising);           // 3. advertises the bootloader service UUID

// In the main loop
bleCom.Process();
```

`Initialize()` does the same as `RegisterService()` and is safe to call again.

### Setup order

| Step | Call | Notes |
|-|-|-|
| 1 | `RegisterService()` | Must run before the radio starts. Returns `busy` once `SetParameters()` has started it |
| 2 | `ble.SetParameters()` | Builds the GATT table and starts the radio |
| 3 | `StartAdvertising()` | Advertises the bootloader UUID unless the config gives `serviceUuids`. Keep the manufacturer data alive while advertising |
| 4 | `Process()` | Call it regularly. It handles connection changes, drains received packets and runs the protocol timeouts |

### Usage with the nRF8001

`BLEAdapterNRF8001` is the nRF8001 as a `BLEAdapter`, so `BLECommunication` runs on the chip with it. Headers: `#include <Drivers/Radio/nRF8001/BLEAdapterNRF8001.h>` and `#include <Utilities/Bootloader/Communication/BLECommunication.h>`.

```cpp
BLEAdapterNRF8001 adapter(spi, requestPin, readyPin, resetPin, &bondStorage);   // bondStorage is optional (nullptr keeps no bonds)
BLECommunication<> bleCom(adapter);

bleCom.RegisterService();                       // 1. GATT table, before the radio starts
BLEAdapter::Parameters parameters;
parameters.deviceName = "MyDevice";
adapter.SetParameters(parameters);              // 2. the chip starts
BLEAdapter::AdvertisingConfig advertising;
bleCom.StartAdvertising(advertising);           // 3. advertises the bootloader service UUID

// In the main loop. The nRF8001 is driven from adapter.Process(), so the application calls it as well
adapter.Process();
bleCom.Process();
```

`spi`, `requestPin`, `readyPin` and `resetPin` are the `ASPI` and `AGPIO` objects of the port. The adapter, the bond storage and the communication object must outlive the radio.

### BLE Service Layout

| UUID | Role |
|-|-|
| `00004242-...` | Bootloader service |
| `00004243-...` | RX characteristic (write with and without response) |
| `00004244-...` | TX characteristic (notify) |

### Wire compatibility with the earlier nRF8001 transport

The nRF8001 transport that this class replaces (`NRF8001Communication`, removed) used the same wire format, so the same clients talk to either one. Same: service and characteristic UUIDs, `CompactStreamingProtocol<20, MaxPacketCount>` framing, 20-byte packets, and the protocol's 512-byte send limit. A larger `SendData()` returns `error` in both. The protocol is reset on connect and on disconnect, and the bootloader receives the empty-span reset signal at those same two points. The fragment format v2 (message ids, last-fragment flag), its duplicate filter and its receive reset come from the shared protocol. `IsReadyToSend()` is `true` only while connected and not transmitting, in both.

Framing loss is reported the same way in both. An outgoing message abandoned after its retries, and a receive reset (a new message started while the previous incoming one was incomplete), both give the bootloader an empty span. See [Fragment Format (v2)](#fragment-format-v2) and the abandoned-message rules in the [Framing and transport rules](#framing-and-transport-rules) section.

Different, and why:

- No `0x2901` descriptors. The adapter has no descriptor API, so the user descriptions "Bootloader", "RX" and "TX" are not published.
- The RX characteristic also accepts writes without response. The nRF8001 side accepted only writes with response. Clients that write with response still work.
- Advertising is restarted after each disconnect. The old nRF8001 driver did this itself, and the ESP32 port does not, so this class does it.
- The receive queue holds whole writes, not bytes. The earlier nRF8001 transport staged received bytes in a ring buffer of `BufferSize` bytes. This class holds `RxQueuePackets` writes, because the host task cannot wait for the application task. A write that does not fit, or a write longer than 20 bytes, is dropped and counted by `GetDroppedPackets()`. The dropped fragment is not acknowledged, so the client retransmits it.

### Framing and transport rules

The transport handles BLE connection and disconnection events, resets the protocol on reconnection, and sends multi-packet messages asynchronously via `CompactStreamingProtocol`.

Receive path:
- Each BLE write is copied in the BLE host task into the receive queue. `Process()` then moves the queued writes into the protocol. The protocol is never called from inside the BLE stack's event processing, so an ACK is never sent re-entrantly.
- Several writes in one `Process()` pass are all kept.
- Empty data is ignored.
- On connect and disconnect the protocol is reset, the receive queue is cleared, and the bootloader receives an empty span (drop partial input, see [Timing and Transport](#timing-and-transport)).

Transmit path:
- `IsReadyToSend()` is `true` only while connected and no fragment transfer is in progress. The bootloader holds its response until then.
- `SendData()` returns `notReady` when not connected, `busy` while the protocol is transmitting, and `error` when the protocol fails. It returns `ok` once the protocol has accepted the message, even if the first fragment could not be handed to the BLE stack yet: the protocol retries that fragment from its timer.
- A TX timeout does not reset the bootloader by itself. Lost fragments are retransmitted by the protocol. Only a message that is abandoned after its retries triggers the empty-span callback (see below).

Receive path, CRC failures: a fragment whose CRC does not match drops one byte and the parser scans on, so a valid fragment directly behind a corrupted one is delivered in the same pass without waiting for a retransmission.

Abandoned messages (both directions):
- Outgoing: a fragment that is not acknowledged within its retries (about 20 s: four timeouts of 5 s) abandons the message. The protocol reports `Timeout` and the transport calls the bootloader with an empty span, which drops partial input and the pending response. The erase and the write stream are not changed. The host sees no response to the command and retries it.
- Incoming: a message that stops before its last fragment is closed when the next message starts. The transport calls the bootloader with an empty span at that point, so the partial input is dropped before the new message is parsed.

### Fragment Format (v2)

Every fragment has the same layout: `typeAndFlags` (1 byte), `payloadSize` (1 byte), `fragmentIndex` (1 byte), payload (up to 16 bytes with 20-byte BLE packets), CRC8. An ACK has no payload.

`typeAndFlags` bit table:

| Bits | Field | Value |
|-|-|-|
| 0 | Packet type | `0` = Data, `1` = Ack |
| 1 | Last fragment | `1` on the final data fragment of a message (also on the only fragment of a one-fragment message). Always `0` in ACKs |
| 2..7 | Message id | `0..63`. Data fragments carry the id of their message. An ACK carries the id of the fragment it acknowledges |

`fragmentIndex` counts the fragments of one message from `0`. An ACK echoes the index of the fragment it acknowledges.

This format is not compatible with the previous one, in which bit 1 was a message toggle and the message id did not exist. Hosts must implement this format on both sides.

Sender rules:
- Each new message takes the next message id, incremented modulo 64. A reset does not restart the count.
- Every data fragment of the message carries its id. The final fragment also carries the last flag. A retransmission is byte-identical to the original fragment.
- An ACK is accepted only while a message is in progress and its message id and fragment index equal the message and the fragment just sent. Any other ACK (a stale ACK for an earlier message or fragment) is ignored.

Receiver rules, for each data fragment with a valid CRC, in this order:
1. Retransmission: the id and index equal those of the last accepted fragment. The fragment is ACKed again and nothing else happens. The payload is not delivered twice.
2. Index 0: a new message. If the previous message never got its last fragment, the receive reset happens first (the bootloader gets an empty span). Then the fragment is ACKed, its payload is delivered if it is not empty, and it opens the new message.
3. Index greater than 0: accepted only while a message is open, with the same id, and the index is the next expected one. Then it is ACKed and delivered. Otherwise the fragment is out of sequence: no ACK, nothing delivered, no state change. The sender then retransmits and eventually abandons the message.

The ACK is sent before the payload is delivered. Empty fragments follow the same sequencing but deliver nothing.

### Threading model

- `onWrite` (RX) and `onEvent` run in the BLE host task. `onWrite` copies a value into a fixed queue of `RxQueuePackets` packets. `onEvent` empties that queue and sets a flag on connect and disconnect, so a packet from an old link never reaches the next one. The critical sections cover only the queue updates.
- If the queue is full, the packet is dropped and counted. `GetDroppedPackets()` returns the count. The protocol's retries recover the stream.
- `Process()`, `SendData()` and the data callback run in the application task. The protocol is used from that task only.

### onEvent takeover

The constructor sets `ble.onEvent`, because the adapter has one event slot. An application that needs the events sets `BLECommunication::onEvent` instead. It runs in the host task, after this class has handled the event. Do not set `ble.onEvent` after the constructor, or this class stops seeing connections.

### Limits and notes

- Call `RegisterService()` before `SetParameters()`. After that the GATT table is fixed.
- The object owns the GATT objects that the adapter points to. It must outlive the radio, and it is not copyable or movable.
- Only `Connected` and `Disconnected` are used. Other events are forwarded to `onEvent`.
- A disconnect and a reconnect that both happen between two `Process()` calls look like one unbroken link, so the protocol is not reset.
- The echo test ran on hardware before the refactor. The refactored version has been compiled (the ESP32 harness check `CheckBleCommunication.cpp`) but not yet run on hardware. The hardware re-run is still to do.

## USBCommunication -- USB Transport

`USBCommunication<TFunction>` carries the bootloader protocol over USB: an `ICommunication` over a buffered USB function, either the CDC-ACM serial port (`CdcAcmFunction`, see [CDC-ACM](../../Protocols/USB/Class/CDC/README.md)) or a vendor bulk function (`VendorBulkFunction`). The function is owned by the application and must outlive the transport. The bootloader calls the transport's `Process()` from its own `Process()`, so the application does not call it.

```cpp
using AppSerial = CdcAcmFunction<512, 256, 4>;
AppSerial serial(Usb::Function(0));
USBCommunication<AppSerial> communication(serial);
```

The application builds and starts the USB device; the transport does not. Give the transport to the `PacketProtocol` where an `ICommunication` is expected, as it is for the other transports.

### Connection

- With a CDC-ACM function, the transport is connected while the device is configured **and** the host has DTR set (the terminal is open). A host that enumerates the port without opening it does not connect the bootloader.
- With a vendor bulk function, it is connected while the device is configured.

### Sending

`SendData()` is all or nothing, which the bootloader relies on. It returns `busy` and queues nothing when the TX ring has no room for the whole packet, and the bootloader sends the packet again from its `Process()`. A packet larger than the TX ring never fits, so the ring must hold the largest response. `IsReadyToSend()` is true while connected and the TX ring has room for at least one byte.

### Receiving

`Process()` takes every received byte and gives it to the data callback, in one or more spans. The callback gets one empty span when the transport was connected and then loses its session: a disconnect, or a configuration or bus reset between two `Process()` calls. The empty span tells the bootloader that its partial frame is lost. A connection that starts later gets no empty span. A reset made from inside the callback is seen in the same `Process()` call: the empty span comes before any byte of the new session, and only one is given.

### Limits and notes

- `MaxPacketSize` is 64, the bulk packet size. `GetMaxPacketSize()` returns it, and the bootloader reports it to the host.
- The callback is the `Callback::Function` of `ICommunication`, a stored lambda that captures at most two pointers' worth of trivially copyable state. It runs from `Process()`, not from the interrupt.
- The transport adds no buffering of its own: the rings of the function are the buffers.
- Tested in the host simulator only (`TestUsbCommunication.cpp`), over both functions. No hardware run is recorded for the USB transport yet.

## Firmware Update Workflow

A typical update sequence from the host side:

1. **Ping** -- verify connection
2. **GetInfo** -- read memory layout, protection level, the largest packet data size (`packetDataMaxSize`) and the cipher (`cipher`). Under read-out protection `Erase`, `Write` and `Finalize` answer `Protected` unless the device sets `allowUpdatesWhenReadProtected`
3. **SetIV** (AES CBC and CTR only; skip when `cipher` is `0` or `1`) -- send a fresh random 16-byte IV for this image. Sending it before `Erase` keeps every image on its own keystream (see [Setting the IV](#setting-the-iv-setiv))
4. **Erase** -- erase firmware area. The erase runs in the background: the answer to `Erase` comes when it is done (`GetStatus` shows `Processing` meanwhile, other image commands answer `Busy`). Restarts the write stream and the AES chain
5. **Write** (repeated) -- stream firmware data in chunks. Only the final chunk may be shorter than the write alignment. Resend the same sequence after a lost response; the device does not write the data twice
6. **GetHash** -- verify SHA256 of the raw data sent (ciphertext in AES mode)
7. **Finalize** -- send the expected `FirmwareHeader` of the plaintext image: `crc32` (CRC32 of the image as stored in flash, i.e. after decryption) and `size` (image length), both little-endian, 8 bytes. The device checks the flash content against both values and answers `ChecksumMismatch` without writing the header if they differ
8. **Verify** -- confirm firmware integrity
9. **Start** or **Reset** -- launch new firmware. The device answers first and acts about 150 ms later

Legacy hosts that cannot compute the CRC can send an empty `Finalize` payload when the device has `requireFinalizeChecksum = false`. That writes the header without a checksum check, so the integrity check is lost. Keep `requireFinalizeChecksum = true` unless every host is updated.

### Retrying after a lost response

A command whose response is lost can be sent again. Whether that is safe depends on the command:

| Command | Safe to repeat | How |
|-|-|-|
| `Write` | Yes | Resend the same sequence. A duplicate sequence is answered without writing the data twice |
| `Read` | Yes, offset form only | Use the offset form (length 4) with the same offset. The streaming form (length 0) is not retry-safe: it advances the read position |
| `Finalize` | Yes | Send the same header again. The device answers `Success` without rewriting an identical stored header |
| `Erase` | Yes, but it restarts the upload | A repeated `Erase` restarts the write stream. Poll `GetStatus` until `Idle`, then send the whole image again |
| `Ping`, `GetInfo`, `GetStatus`, `GetHash`, `Verify` | Yes | Idempotent. Send again |
| `ResetWritePos`, `ResetReadPos` | Yes | Idempotent as long as no `Write` was accepted in between. A repeated `ResetWritePos` after a `Write` discards that data |

## On VUB

The bootloader's commands also run over VUB Requests (`Protocols/VUB`). The device side is three headers in `Utilities/Bootloader/Vub/`:

- `Commands.h`: the command ids (the wire codes of the packet protocol), the request and reply bodies, `BootloaderOptions` and the command set `BootloaderCommandsOf<options>`.
- `ImageSink.h`: `ImageSink<Core>`, the sink of an upload. Each part goes to the core's write stream.
- `Device.h`: `Device<Core, core, options, interimMs>`, the handlers of the commands, and `FlashSource<Core>`, the source of a download. The core is bound by a reference template argument (`core` is a static object of the loader), and `Device::ResetState()` runs before the stack is destroyed. `DeviceHandlersOf<Core, core, options, interimMs>` is the handler table for the same options.

The core has no wire protocol here: the handlers call its gates (`WriteGate`, `ReadGate`, `FinalizeGate`, and the `Unchecked` calls behind them), so the same image rules apply as on the old packet protocol.

### Options

`BootloaderOptions` (in `Commands.h`) says which optional commands the device has. An optional command that is off is not in the command set, so a request for it is refused by the layer as not supported (the requester's final carries `ResultStatus::notSupported`). Its handler, its body code and its download path are not compiled into the image.

| Option | Default | Effect |
|--------|---------|--------|
| `read` | `false` | the Read command and its download (`FlashSource`, the transfer sender) |
| `unlockDevice` | `false` | the UnlockDevice command |
| `userData` | `false` | the UserData command |
| `tickets` | `1` | the requests the device holds at once: the stack's `Tickets(options.tickets)` |

- **Why the defaults are off.** The tool's flash flow (GetInfo, Erase, Upload, Finalize, Verify, Start) uses none of the three optional commands. Read is refused under AES in any case. A board that needs UnlockDevice (read-out protection on STM32) or UserData turns it on, and pays for it only then. The size rows below show the cost.
- **Two sets.** `DefaultOptions` is the defaults. `AllOptions` is every option on, with four tickets: the command set the unit tests and the all-commands size row use.
- **Stack.** The application builds the stack with the same options: `VUB::Requests<BootloaderCommandsOf<options>, DeviceHandlersOf<Core, core, options>>`, and `.Tickets(options.tickets)`.
- **One ticket.** An erase holds its ticket for the whole erase. A request that arrives during the erase is refused by the layer with `ResultStatus::busy`: the requester's final carries that result, and no `BootloaderStatus`. So with the defaults a GetStatus during an erase is refused busy. The host waits for the erase's final instead; the interims keep the erase's request alive. With four tickets GetStatus works during an erase, as it did before the options.
- **Upload.** The upload holds the only ticket too, so with one ticket a request during an upload (GetStatus included) is refused busy by the layer.

### getInfo's bit field

The last byte of the GetInfo reply, `InfoReply::commands`, has one bit for each optional command the device has: `OptionalCommandBits::read` (0x01), `unlockDevice` (0x02) and `userData` (0x04). The defaults give 0, and `AllOptions` gives 0x07. A host reads the bits in the GetInfo it sends anyway.

The other choice was a probe: a request for each optional command, and the notSupported answer as the signal. That is a round trip per command, and a busy device can answer with busy, which a host may read as a missing command. The byte is in a reply that exists already, and it answers in one exchange. The reply grows from 19 to 20 bytes.

### Command table

Every reply carries a `BootloaderStatus` (the values of the packet protocol). Timeouts are in milliseconds: the reply deadline is what the requester waits for the final, the ticket deadline is what the device keeps the ticket for.

| Id | Command | Request body | Reply body | Mode | Reply / ticket timeout |
|----|---------|--------------|------------|------|------------------------|
| 0x02 | GetInfo | none | `InfoReply` (with the optional-command bits) | Final | 1000 / 1000 |
| 0x10 | Erase | none | none | Interim (Busy, no body) | 3000 / 3000 |
| 0x11 | Upload | none (the parts are the transfer) | none | Upload | 1000 / 60000 |
| 0x12 | Read (option `read`) | `ReadRequest` (offset, size) | none (the parts are the transfer) | Download | 1000 / 60000 |
| 0x13 | Verify | none | none | Final | 3000 / 3000 |
| 0x14 | Finalize | `FinalizeRequest` (CRC-32, size) | none | Final | 3000 / 3000 |
| 0x18 | SetInitializationVector | `InitializationVectorRequest` (16 bytes) | none | Final | 1000 / 1000 |
| 0x20 | Start | none | none | Final | 1000 / 1000 |
| 0x21 | Reset | none | none | Final | 1000 / 1000 |
| 0x30 | GetStatus | none | `StatusReply` (state, bytes received) | Final | 1000 / 1000 |
| 0x40 | UnlockDevice (option `unlockDevice`) | `UnlockRequest` (password tail, up to 48 bytes) | none | Final | 60000 / 60000 |
| 0x50 | UserData (option `userData`) | `UserDataRequest` (operation, data type, data tail, up to 48 bytes) | `UserDataReply` (data tail) | Final | 3000 / 3000 |

Ping is the built-in ping of VUB, not a command here.

### Behavior

- **Erase.** The erase runs step by step in `Process`. While it runs, the device sends an interim (Busy, no body) every `EraseInterimMs` (1000 ms); the deadlines are `EraseDeadlineMs` (three periods), so one interim lost in a retry chain does not end the request. The final is the erase's status.
- **Busy during an erase.** Upload, Reset, UnlockDevice and UserData are refused with Busy. GetStatus works during an erase when the device has more than one ticket. With the default one ticket the layer refuses it busy first (see Options).
- **Busy during an upload.** Erase, SetInitializationVector and UnlockDevice are refused with Busy while an upload is open, so the image does not change under the parts that come next. Reset is not refused: it ends everything. The old packet protocol allowed the three (its erase and vector restart the write stream); the VUB device refuses them.
- **Upload.** A transfer of parts of `TransferPartBytes` (48 bytes, a multiple of the 16-byte AES block). `ImageSink` takes only the next offset: a part past the next offset is Busy (the receiver drops it and asks again), a part below it is invalidData, a part past the declared size or the region is outOfRange. Every part runs the core's write gate before it is written. A core write error, or a refused gate, ends the transfer and fails the core's write stream: the requester's final carries invalidData, and Finalize answers the stored error (a refused Busy is stored as Error, so Finalize does not ask for a retry forever). An upload whose part size is not a multiple of 16 is refused with InvalidParameters.
- **Finalize.** Checks the CRC-32 and the size of the image in flash against the host's values, end to end. A failed write therefore fails Finalize too.
- **Read.** A download of the written bytes from an offset, when the `read` option is on. Past the written bytes the reply is EndOfData. Read is refused under AES (the read gate). With the option off the layer refuses it as not supported.
- **Tails.** UnlockDevice and UserData (when their options are on) carry their bytes in a tail of at most `TailMaxBytes` (48) bytes. The stack's payload has to hold a whole body with its tail, and `Device.h` checks that at compile time.

### Not carried over

- No transfer CRC: the frame CRC-16 of the stack checks each packet, and Finalize checks the image.
- No GetHash, ResetWritePos or ResetReadPos commands: the host does not use them over VUB.
- The sink's Finish is a no-op. A plain FLASH loader pads an unaligned last write itself; an AES loader in ECB or CBC needs whole blocks, which the host pads as it does today.

<<<<<<< HEAD
### Restarts without sessions

The bootloader's Reliable is sessionless (`Sessionless()`, see [Reliable](../../../Common/Protocols/VUB/Layer/Reliable#without-sessions)), so a restart is not reported to the host the way a session would report it. Three consequences hold, and the tool is built around them:

- **A resent request after a device reboot runs again.** The rebooted device has no memory of the requests it passed up before the reboot, so a copy of one of them that arrives after the reboot is passed up and run again. The tool never has two requests open at once: each request waits for the previous one's final (the flash procedure is strictly sequential). So a copy of an Erase is resent only while that Erase is still open, which is before any upload of the run. On an in-order link a copy in flight arrives before the packets that follow it, so the duplicate erases again before the upload starts, never after it. A device reboot during the run breaks it: the upload state is lost, and the host's open request ends with `reset` (restart detected) or `timeout` (not detected). Either way the procedure fails and starts again from Erase.
- **A host restart can be taken for an acknowledgement of an old run.** The host starts each run with `SetStart` and a random number. Packets of the old run still on the link may then acknowledge a packet of the new run that has the same number. The chance is about `window / 2^16` (4 in 65536 for the window of 4) per host restart.
- **A device reboot during the procedure makes the tool restart the procedure.** The tool does not resume a flash after a reboot: it reports the failure and starts again from Erase.

### Links

Every link of the bootloader carries the same byte stream: the frames of the chain, which is `VUB::Requests` over `VUB::ReliableOf<96, 4>` (sessionless, three retries, 200 ms, window 4), the CRC-16 and `VUB::Cobs`. Serial, USB CDC and BLE differ only in how the bytes move. A bootloader that does not use a link does not link its code.

- **BLE.** `BLEVubCommunication<>` (`Utilities/Bootloader/Communication/BLEVubCommunication.h`) registers the bootloader's GATT before the radio starts: service `4242`, RX `4243` (write and write without response) and TX `4244` (notify). It owns a `VUB::BleLink` over those characteristics and advertises the service. The chunks are 20 bytes, with no header and no acknowledgement of their own, since Reliable does the delivery. The setup order is `RegisterService()`, then `ble.SetParameters()`, then `StartAdvertising()`, then the stack's and the class's `Process()` in the loop. The old `BLECommunication.h` stays until the removal of the packet protocol.
  - `Process()` restarts the advertising after each disconnect, on every port. The nRF8001 stops advertising at a disconnect, and the ESP32 port does not restart it.
  - The old class sent four reset signals to the bootloader: on connect, on disconnect, on a failed outgoing message, and on a receive reset. On VUB a connect and a disconnect reach the stack through the link's `ConnectionIsPeer` trait, which closes an open upload with `reset` and drops the peer's held packets, while an erase runs to its end. A failed outgoing message is a request that Reliable gave up on, and it ends with its result. A receive reset is Reliable's sequence check. The class sends no reset signal of its own.
  - The nRF8001 is tested end to end: an upload with the chip out of data credit in the middle of the stream still finalizes (`Utilities/Bootloader/.test/unit/TestBootloaderVubNrf8001.cpp`).
- **USB.** A composition, with no class of its own. The device's stack is the chain above over `VUB::CdcLink` of the application's CDC function. CDC-ACM is the link of the tool's `cdc` transport, so it is the link here. `VUB::BulkLink` takes the same chain for a vendor bulk pair, if a product needs it. The link's packets are 128 bytes, so the 96-byte payload and its headers fit.

```cpp
using BootloaderUsbFunction = CdcAcmFunction<512, 256, 2>;
using BootloaderUsbLink = VUB::CdcLink<BootloaderUsbFunction, 128>;
BootloaderUsbLink usbLink(usbCdc);   // usbCdc: the application's CDC function, built from its USB descriptors

// The stack and the device are the BLE device's, with usbLink as the link: the chain of TestBootloaderVubCdc.cpp.
BootloaderUsbStack usbStack(usbLink);

void BootloaderLoop(uint32 nowMs) {
	usbStack.Process();                  // polls the CDC link, then sends what is queued
	BootloaderUsbDevice::Process(nowMs); // the erase, its interims, and the scheduled Start or Reset
}
```

The composition is compiled and run in `TestBootloaderVubCdc.cpp` with a double that has the members of `CdcAcmFunction` that a link uses. The real function needs a USB descriptor layout, which the unit tests of the bootloader do not build.

## Host Tests

The PC tests of the bootloader are in `.test/unit`. They compile the real `FLASHBootloader`, `AESFLASHBootloader` and
`CompactStreamingProtocol` classes with g++ and replace only `VHAL.h`, with a simulated clock and an in-memory NOR flash. Run them
with `./test.cmd Bootloader`. The same label runs the end-to-end suite of the `.tool` folder, which drives the device simulator over VUB (`--protocol vub` is the simulator's default; `--protocol packet` selects the old packet protocol).

Forty-one test cases in three programs cover the protocol. The streaming protocol's thirteen cases are in its own module.

- Packet parsing: a length byte above the packet data size is rejected without writing past the packet object. A partial packet
  is dropped once `packetTimeoutMs` has passed since it reached the front of the buffer. A stale header behind steady traffic is
  dropped, while a packet whose bytes arrive slowly, within the timeout per packet, is processed. A transport reset during an
  erase keeps the erase running.
- Responses: a response refused by a busy transport is kept and sent later, and no response is lost or skipped. A queued Read
  survives a transport reset without skipping data. Start, Finalize and SetIV answer Busy while an erase runs, and so do Reset, UnlockDevice and UserData. An erase step that returns an
  unexpected status answers Error and returns to Idle.
- Read at an offset: the offset form does not move the streaming position. An offset at or past the end answers EndOfData, and a
  payload of any other length is refused.
- Write stream: the sequence number is an ordinary value, including 0xFF. A retry with the same sequence is answered and not
  written twice. A flash failure is sticky until Erase. ResetWritePos restarts the stream, and the new size is what Finalize
  records. Only the final chunk may be unaligned, and a Write never reaches into the firmware header.
- Finalize and Verify: the header holds the CRC-32 and size of the image. A wrong CRC answers ChecksumMismatch and writes no
  header. An empty payload is refused unless the host opts out of the checksum. A Finalize repeated after a lost response writes
  nothing, which matters on flash that cannot be programmed twice. Finalize during an erase answers Busy.
- Read-out protection: level 1 refuses Erase, Write and Finalize unless updates are allowed, and Read answers Protected. Level 2
  makes Initialize fail. An 8-byte write alignment works end to end, including the header.
- Status and information: GetStatus returns the state and the byte count in its 8-byte layout. GetInfo reports the packet data
  size and the cipher id.
- Start: Start answers Success first, and the application starts after the flush delay.
- AES: CTR runs as one continuous stream, checked against an independent reference. CBC restarts its chain on Erase, and an
  incomplete cipher block fails Finalize. Read is refused in encrypted mode. A key of the wrong size fails Initialize.
- SetIV: an image encrypted under an IV sent with SetIV decrypts. SetIV is refused by the plain and ECB bootloaders, needs a
  16-byte IV for CBC, answers Busy during an erase and Protected under read-out protection.

These tests prove the protocol on the PC only. Flash timing, the word programming of a real flash, the read-out protection of a
real device, interrupts and the transports on hardware are not covered by them.

## Size

`Bootloader.size.Size` (`.test/size/Size.cmake`) measures the bootloader image at -Os on a Cortex-M4 and a Cortex-M0+, with the
ARM compiler, in bytes of text and RAM (data plus bss). Each row is a probe minus its baseline. The baselines are the loop over the
same kind of link with nothing on it: `SizeBaselinePacket` for the packet link (the BLE rows and the protocol alone) and `SizeBaselineRaw`
for the raw link (the USB row). So the stub link's own code cancels, and a row is the protocol and the bootloader. The probes link the
loaders with a stub flash and stub transports. Run it with `./test.cmd -R "Bootloader\.size\.Size"`.

| Case | Baseline | M4 text | M4 RAM | M0+ text | M0+ RAM |
|---|---|---:|---:|---:|---:|
| FLASHBootloader over CompactStreamingProtocol<20, 4> (BLE shape) | packet link | 7724 | 3148 | 8436 | 3148 |
| AESFLASHBootloader<AES128, CTR> over CompactStreamingProtocol<20, 4> | packet link | 10720 | 3944 | 11292 | 3944 |
| FLASHBootloader over a raw link (USB shape) | raw link | 5588 | 2052 | 6240 | 2052 |
| CompactStreamingProtocol<20, 4> alone on the packet link | packet link | 1764 | 684 | 1804 | 684 |
| FLASHBootloader over VUB, default options | VUB transport | 10632 | 968 | 11256 | 968 |
| FLASHBootloader over VUB, all commands | VUB transport | 14316 | 1768 | 15044 | 1768 |
| FLASHBootloader over VUB, default options, whole image | raw link | 12044 | 2952 | 13092 | 2952 |
| FLASHBootloader over VUB over BleLink, default options, sessionless | VUB transport over BleLink | 10408 | 964 | 10964 | 964 |

The two VUB rows' baseline is `SizeBaselineVub`: the same stub stream link, the sessionless Reliable (`Sessionless()`, so no sync, boot value or tag), CRC-16 and COBS, with no Requests layer and no bootloader. The default row (10632 bytes of M4 text) is the device's Requests layer with the required commands, the upload sink, and the core, over the same transport. The all-commands row adds Read (the download and its flash source), UnlockDevice and UserData: 3684 bytes of M4 text and 800 bytes of RAM more, and 3788 bytes more of M0+ text.

The whole-image row is the default image against `SizeBaselineRaw`, the raw link with nothing on it, so the transport counts: the COBS, CRC-16 and Reliable code, with the Requests layer and the bootloader. Set it beside the BLE row (7724 bytes of M4 text), which is the old protocol over the same kind of link. The BLE row subtracts the packet link instead of the raw one, so the two are not the same subtraction, and the whole-image row is the figure for the whole VUB image.

The VUB-over-BLE row subtracts `SizeBaselineVubBle`, the same transport over `BleLink` on a stub BLE adapter (`SizeBleAdapter.h`), so the link cancels and the row is the Requests layer and the bootloader, with the sessionless chain.

The BLE rows keep the stub's CSP adapter (`SizeCspLink`, the `ICommunication` shape of `BLECommunication`), which is not in the baseline.

## API Reference

### Enums

**Command** -- `uint8` command codes (see [Commands](#commands) table).

**BootloaderStatus** -- `uint8` response codes (see [Response Statuses](#response-statuses) table).

**State** -- `uint8` values sent by `GetStatus`: `Idle = 0`, `Receiving = 1`, `Processing = 2`, `Error = 3` (see [States](#states)).

**ResultStatus** -- general result type of the virtual methods and of `ICommunication` (for example `ok`, `inProgress`, `busy`, `error`, `invalidParameter`, `accessError`, `notSupported`).

### Structs

| Struct | Fields | Description |
|-|-|-|
| `FirmwareHeader` | `crc32`, `size` | 8-byte firmware validation header (little-endian in the `Finalize` payload) |
| `CommandPacket` | `header`, `sequence`, `command`, `length`, `data[PacketDataMaxSize]` | Incoming command |
| `ResponsePacket` | `header`, `sequence`, `status`, `length`, `data[PacketDataMaxSize]` | Outgoing response |

### GetStatus Response

`GetStatus` answers 8 bytes. The layout is a packed struct with all bytes zero-initialised, so no stack contents leak:

| Offset | Size | Field |
|-|-|-|
| 0 | 1 | `state` (`State` value) |
| 1 | 3 | `reserved` (always `0`) |
| 4 | 4 | `bytesReceived` (little-endian on the ARM targets) |

`bytesReceived` counts the bytes accepted by `Write` since the last `Erase` or `ResetWritePos`.

### GetInfo Response

`GetInfo` answers 24 bytes, little-endian on the ARM targets:

| Offset | Size | Field |
|-|-|-|
| 0 | 8 | `bootloaderVersion` |
| 8 | 4 | `maxPacketSize` (transport limit, from `ICommunication::GetMaxPacketSize()`) |
| 12 | 4 | `memoryStart` |
| 16 | 4 | `memorySize` |
| 20 | 1 | `protectionLevel` (`0` Level0, `1` Level1, `2` Level2, `255` unknown) |
| 21 | 1 | `accessDenied` (`0` allowed, `1` denied) |
| 22 | 1 | `packetDataMaxSize`: largest packet data length the bootloader accepts (`PacketDataMaxSize`, capped at 255; `240` by default) |
| 23 | 1 | `cipher`: `0` none/unknown, `1` AES-ECB, `2` AES-CBC, `3` AES-CTR. The key size is not reported |
