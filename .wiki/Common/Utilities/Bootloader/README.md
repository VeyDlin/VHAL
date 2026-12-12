# Bootloader

Extensible firmware bootloader framework with a VUB command set, Flash memory support, optional AES encryption, and pluggable communication links (BLE and USB CDC).

Citations of the old nRF8001 driver (`nRF8001.h`, `BLE*.h`, `utility/...`) and of `NRF8001Communication.h` refer to them as they were at commit d693b65, before they were removed.

## Table of Contents

- [Architecture](#architecture)
- [Quick Start](#quick-start)
- [ICommunication -- Communication Interface](#icommunication----communication-interface)
- [ImageCore -- Image Work](#imagecore----image-work)
  - [Virtual Methods to Implement](#virtual-methods-to-implement)
  - [Write Stream](#write-stream)
  - [Firmware Header](#firmware-header)
  - [States](#states)
  - [Status Codes](#status-codes)
- [FLASHBootloader -- Flash Memory Bootloader](#flashbootloader----flash-memory-bootloader)
- [AESFLASHBootloader -- Encrypted Bootloader](#aesflashbootloader----encrypted-bootloader)
- [Host Tool (vboot)](#host-tool-vboot)
- [On VUB](#on-vub)
  - [Links](#links)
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
|     Device (VUB)        |  <-- The commands as VUB Requests, over the core's gates
+--------------------------+
|   VUB stack (Requests,   |  <-- Reliable, CRC-16, COBS framing
|   Reliable, CRC, COBS)   |
+--------------------------+
|   VUB link (BLE, CDC)    |  <-- Moves the bytes: BLEVubCommunication, CdcLink
+--------------------------+
```

`ImageCore` is the image work. `Device` runs the bootloader's commands over a VUB stack, and the stack runs over a link, so one loader can be carried over any link. Inheritors of the loaders only implement platform-specific operations, and the application builds the device over the loader and the stack over the link.

## Quick Start

```cpp
#include <Utilities/Bootloader/Loader/FLASHBootloader.h>
#include <Utilities/Bootloader/Communication/BLEVubCommunication.h>
#include <Utilities/Bootloader/Vub/Device.h>

// 1. Implement a concrete loader. It has no transport: the flash and the region only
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

// 2. Wire everything together. The loader has static storage: the device binds it as a template argument
MyBootloader bootloader(flashAdapter);
using BootloaderDevice = Device<MyBootloader, bootloader>;

uint32 BoardClockUs();                                         // the board's clock in microseconds
void OnPacket(const VUB::Meta&, std::span<const uint8>) {}     // packets outside a request: none on a bootloader

// The device's stack, the one TestBootloaderVubBle.cpp runs: the bootloader's commands and handlers, sessionless Reliable,
// CRC-16 and COBS over the BLE link
using BootloaderStack = VUB::Stack<+[]() {
    return VUB::Builder()
        .SendQueue(4)
        .Layer<VUB::Requests<BootloaderCommandsOf<DefaultOptions>, DeviceHandlersOf<MyBootloader, bootloader>>>()
            .Tickets(DefaultOptions.tickets).AnswerPing(16).Transfers(1).PartBytes(TransferPartBytes)
        .Layer<VUB::ReliableOf<96, 4>>().Sessionless().Retries(3).TimeoutMs(200).Window(4)
        .Transform<VUB::Crc<Checksum::Crc16Modbus>>()
        .Framing<VUB::Cobs>()
        .Link<BLEVubCommunication<>::LinkType>()
        .MaxPayload(96)
        .ReceiveRing(1024)
        .OnReceive<&OnPacket>()
        .Clock<&BoardClockUs>();
}>;

BLEVubCommunication<> bleLink(ble);     // ble: the BLEAdapter of the port, such as ABLE on ESP32
BootloaderStack stack(bleLink.Link());

void Setup() {
    bootloader.PrepareInitialization(); // the early hook, the boot request and the access level, before the transport starts
    bleLink.RegisterService();          // 1. GATT table, before the radio starts
    ble.SetParameters({ .deviceName = "MyDevice" });  // 2. the radio starts
    bleLink.StartAdvertising({});       // 3. advertises the bootloader service UUID
    bootloader.CompleteInitialization();
}

int main() {
    Setup();
    while (true) {
        bleLink.Process();
        stack.Process();
        BootloaderDevice::Process(System::GetMs());
    }
}
```

The stack also needs the includes of its blocks: `Protocols/VUB/Stack.h`, `Protocols/VUB/Requests.h`,
`Protocols/VUB/Layer/Reliable.h`, `Protocols/VUB/Transform/Crc.h`, `Protocols/VUB/Framing/Cobs.h` and
`Utilities/Checksum/CRC/Preset/Crc16Modbus.h`. The device's `Process()` takes the clock in milliseconds, and it runs the erase, its interims and the scheduled Start or Reset. See [ImageCore](#imagecore----image-work) for the two initialization calls.

## ICommunication -- Communication Interface

Abstract interface for plugging in any transport layer (UART, BLE, USB, SPI). The bootloader's own links no longer use it: they are VUB links (see [Links](#links)). It stays as the transport shape of the size probes' raw link.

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
- An empty span passed to the callback means "the transport lost framing (reconnect, or a message it could not complete)".
- `SendData()` returns `ResultStatus::ok` when the data was sent, `ResultStatus::busy` when the transport cannot take it yet (the caller retries once `IsReadyToSend()` is true), `ResultStatus::notReady` when not connected, and any other status when the data was dropped.
- `GetMaxPacketSize()` returns payload size without protocol overhead.

## ImageCore -- Image Work

Template class that holds the image work: the write stream, the read, the erase, the firmware header, the scheduled start and reset. It has no wire format and no transport, so its public operations are the same for any link. `FLASHBootloader` and `AESFLASHBootloader` derive from it and implement its hooks. `Device` (see [On VUB](#on-vub)) runs the commands over it.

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
| `OnBeforeInitialize()` | No-op | Early init (e.g., Flash setup). Return an error to make `PrepareInitialization()` fail (for example a wrong AES key size) |
| `OnCheckAccessLevel()` | Allow | Whether flash changes are allowed at all. When it returns an error, `PrepareInitialization()` returns that error before the transport starts (FLASHBootloader: RDP Level 2) |
| `OnInitialize()` | No-op | Post-check initialization, run by `CompleteInitialization()` |
| `GetProtectionLevel()` | `nullopt` | Return RDP level for `GetInfo` |
| `IsMemoryProtected()` | `false` | Read-out protection. Refuses `Read` and, unless `allowUpdatesWhenReadProtected` is set, `Erase`, `Write` and `Finalize`; `UnlockDevice` is needed only while it returns `true` |
| `IsReadBackAllowed()` | `true` | Return `false` to refuse `Read` with `Protected` (used by AES mode) |
| `GetWriteAlignment()` | `1` | Required alignment of write addresses and of all chunks except the last one (see [Write Stream](#write-stream)) |
| `OnStreamReset()` | No-op | Called when the write stream restarts (`Erase`, `SetInitializationVector`). Restore per-image state such as a decryption chain |
| `OnSetInitializationVector(iv)` | `InvalidCommand` | Stores the IV of the next image for the `SetIV` command. `AESFLASHBootloader` overrides it. Returns `Success` when the write stream restarted |
| `GetCipherId()` | `0` | Cipher reported in the `cipher` byte of `GetInfo`: `0` none/unknown, `1` AES-ECB, `2` AES-CBC, `3` AES-CTR. AESFLASHBootloader overrides it |
| `OnEncryptData(data)` | Passthrough | Encrypt data for Read responses |
| `OnDecryptData(data)` | Passthrough | Decrypt data from Write commands. Return an empty span on failure |
| `OnHasEnoughData(buffer)` | `size > 0` | Check if buffer has enough for processing |
| `OnGetRequiredBytes(buffer)` | All | How many bytes to consume |
| `OnFinalizeFirmware()` | Write header | Create the header from `bytesWritten` (called after the host checksum check) |
| `OnUnlockDevice(password)` | Not supported | Remove read protection. Implement it with `UnlockWithPassword` (FLASHBootloader); there is no default password |

### Status Codes

The `BootloaderStatus` codes. The VUB replies carry them (see [On VUB](#on-vub)), and the core's gates answer with them.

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

The firmware image is written as a stream of chunks, through the core's write gate (`WriteGate`, `Write`) for the upload of the VUB device. The core keeps the stream state (write position, bytes received, and the decryption state in AES mode). The stream is restarted by `Erase` and `SetInitializationVector`, which both reset it to position 0, and `Erase` also clears the failure state.

- **Write failure.** When a write fails (flash write error, decryption failure, or misaligned data), the core records the error and enters the failed stream state. Every later write then answers the same error. Only `Erase` clears this state.
- **Finalize and the failure state.** `Finalize` answers the stored write error if the stream failed. It also answers `Error` when an incomplete cipher block is still waiting (for example an AES image whose length is not a multiple of 16), because the image is truncated.
- **Write alignment.** Only the final chunk of an image may be shorter than the write alignment (`GetWriteAlignment()`). Any write after a short chunk is refused with `Error`. Writes must end at or before the firmware header at the end of the region (`GetFirmwareHeaderAddress()`).

### Start and Reset

`Start` and `Reset` answer `Success` first. The core then waits `150 ms` (an internal constant, `responseFlushDelayMs`) and performs the jump or reset from the device's `Process(nowMs)`, after the response has been flushed.

### Public API

`ImageCore` (on the loader, for the application's own setup and checks):

```cpp
// The initialization runs in two parts around the transport: the early hook, the boot request and the access level
// come first, then the application starts the transport, then the rest of the initialization
ResultStatus PrepareInitialization();
ResultStatus CompleteInitialization();

// Register a handler for UserData commands
void SetUserDataHandler(UserDataHandler handler);

// Set bootloader version reported by GetInfo
void SetBootloaderVersion(uint64 version);

// True while an erase runs
bool IsBusy() const;
```

#### Public Knobs

The loader's knobs are `checkFirmware`, `requireFinalizeChecksum` and `allowUpdatesWhenReadProtected`.

| Member | Default | Description |
|-|-|-|
| `checkFirmware` | `true` | `Start` checks the stored firmware header first and answers `Error` when it is invalid |
| `requireFinalizeChecksum` | `true` | When `false`, `Finalize` without an expected header is accepted and writes the header without a checksum check. Use only for legacy hosts that do not send the expected header |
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

Extends `ImageCore` with `AFLASH` adapter integration. Provides concrete implementations of `OnWriteMemory`, `OnReadMemory`, `OnCheckAccessLevel`, `GetWriteAlignment`, and memory parameter methods. `OnUnlockDevice` has no default; an inheritor implements it, usually with `UnlockWithPassword`. The loader has no transport: a `Device` over a VUB stack runs it (see Quick Start).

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
- Only the final chunk of an image may be unaligned. The host can send 48-byte upload parts and a short tail, for example `1001` bytes as twenty 48-byte parts and one 41-byte part, with `writeAlignment = 4`.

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

The core refuses a password under 16 bytes, and the helper requires the password to have exactly the size of the expected value. The example therefore uses a 16-byte `std::array`:

```cpp
class MyBootloader : public FLASHBootloader<> {
protected:
    ResultStatus OnUnlockDevice(std::span<const uint8> password) override {
        // 16 bytes is the minimum the core accepts; the value comes from secure storage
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
| `CBC` | Via `currentIV`; restarted by `Erase` and `SetInitializationVector` | Multiple of 16 bytes | A partial final block makes `Finalize` answer `Error` |
| `CTR` | One continuous stream over the whole image | Any size | Standard AES-CTR, see below |

**CTR stream.** The keystream for byte `o` of the image (counted from 0 since the last `Erase` or `SetInitializationVector`) is byte `o % 16` of `AES-ECB(IV + o / 16)`. The counter is a 128-bit big-endian integer with carry, the same convention as standard AES-CTR. A host that encrypts the whole image with one continuous AES-CTR stream and this IV produces data that the device decrypts correctly, in any part sizes. The device does not call `SetIV` per chunk.

**CBC.** The chain is restarted by `Erase` and `SetInitializationVector`, so a second upload in the same session (after `Erase`) decrypts correctly.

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

`SetIV` restarts the write stream: the write position, the byte counters and the CTR offset go back to zero, and the CBC chain restarts from the new IV. Send `Erase` after it to clear the flash for the new image.

### Security Notes

- The destructor wipes `iv`, `currentIV` and the decryption buffer. AES does not wipe its round keys.
- Decryption errors return an empty span (never partial data). The write stream then fails with `CryptoError` (see [Write Stream](#write-stream)).
- ECB/CBC modes require data aligned to 16-byte blocks; CTR works with any size.
- For CBC, the IV chains across consecutive decrypt calls and restarts on `Erase` and `SetInitializationVector`.

## Host Tool (vboot)

`.tool` in this folder holds `vboot`, a Node.js command-line tool for the host side: AES key files, firmware packages (`.vbp`, plain or encrypted, with a random IV per image), flashing over BLE, image conversion and factory images. It also has a device simulator built from these sources. The tool speaks the VUB stack (`vboot` 2.0.0), and so does its device simulator. `vboot` 1.0.0 is the last version that speaks the packet protocol of the devices before this one. Full documentation: [vboot -- Bootloader Host Tool](/docs/Common/Utilities/Bootloader/.tool).

```
cd VHAL/Common/Utilities/Bootloader/.tool && npm install
node src/cli.ts key generate -o app.key
node src/cli.ts pack app.elf -o app.vbp --key app.key
node src/cli.ts flash app.vbp --start
```

`vboot flash` runs the workflow below, including the retry rules.

## Firmware Update Workflow

A typical update sequence from the host side:

1. **Ping** -- verify connection
2. **GetInfo** -- read memory layout, protection level and the cipher (`cipher`). Under read-out protection `Erase`, `Write` and `Finalize` answer `Protected` unless the device sets `allowUpdatesWhenReadProtected`
3. **SetIV** (AES CBC and CTR only; skip when `cipher` is `0` or `1`) -- send a fresh random 16-byte IV for this image. Sending it before `Erase` keeps every image on its own keystream (see [Setting the IV](#setting-the-iv-setiv))
4. **Erase** -- erase firmware area. The erase runs in the background: the answer to `Erase` comes when it is done (`GetStatus` shows `Processing` meanwhile, other image commands answer `Busy`). Restarts the write stream and the AES chain
5. **Upload** -- stream the image as the upload transfer, in parts of `TransferPartBytes` (48 bytes). Only the final part may be shorter than the write alignment. See [Behavior](#behavior)
6. **Finalize** -- send the expected header of the plaintext image: `crc32` (CRC-32 of the image as stored in flash, i.e. after decryption) and `size` (image length), little-endian. The device checks the flash content against both values and does not write the header if they differ
7. **Verify** -- confirm firmware integrity
8. **Start** or **Reset** -- launch new firmware. The device answers first and acts about 150 ms later

### Retrying after a lost response

A command whose response is lost can be sent again. Whether that is safe depends on the command:

| Command | Safe to repeat | How |
|-|-|-|
| `Read` | Yes | The request carries its offset, so the same request returns the same bytes |
| `Finalize` | Yes, on the same image | The image is checked again. A header already in flash that is the same is not programmed again, so flash that refuses a second program (G0, G4) answers `Success` |
| `Erase` | Yes, but it restarts the upload | A repeated `Erase` restarts the write stream. Wait for the Erase's final, then send the whole image again |
| `GetInfo`, `GetStatus`, `Verify` | Yes | Idempotent. Send again |

## On VUB

The bootloader's commands run over VUB Requests (`Protocols/VUB`), on every link. The device side is three headers in `Utilities/Bootloader/Vub/`:

- `Commands.h`: the command ids, the request and reply bodies, `BootloaderOptions` and the command set `BootloaderCommandsOf<options>`.
- `ImageSink.h`: `ImageSink<Core>`, the sink of an upload. Each part goes to the core's write stream.
- `Device.h`: `Device<Core, core, options, interimMs>`, the handlers of the commands, and `FlashSource<Core>`, the source of a download. The core is bound by a reference template argument (`core` is a static object of the loader), and `Device::ResetState()` runs before the stack is destroyed. `DeviceHandlersOf<Core, core, options, interimMs>` is the handler table for the same options.

The core has no wire protocol here: the handlers call its gates (`WriteGate`, `ReadGate`, `FinalizeGate`, and the `Unchecked` calls behind them), so the image rules are the core's.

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

Every reply carries a `BootloaderStatus` (the values of [Status Codes](#status-codes)). Timeouts are in milliseconds: the reply deadline is what the requester waits for the final, the ticket deadline is what the device keeps the ticket for.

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
- **Busy during an upload.** Erase, SetInitializationVector and UnlockDevice are refused with Busy while an upload is open, so the image does not change under the parts that come next. Reset is not refused: it ends everything.
- **Upload.** A transfer of parts of `TransferPartBytes` (48 bytes, a multiple of the 16-byte AES block). `ImageSink` takes only the next offset: a part past the next offset is Busy (the receiver drops it and asks again), a part below it is invalidData, a part past the declared size or the region is outOfRange. Every part runs the core's write gate before it is written. A core write error, or a refused gate, ends the transfer and fails the core's write stream: the requester's final carries invalidData, and Finalize answers the stored error (a refused Busy is stored as Error, so Finalize does not ask for a retry forever). An upload whose part size is not a multiple of 16 is refused with InvalidParameters.
- **Finalize.** Checks the CRC-32 and the size of the image in flash against the host's values, end to end. A failed write therefore fails Finalize too.
- **Read.** A download of the written bytes from an offset, when the `read` option is on. Past the written bytes the reply is EndOfData. Read is refused under AES (the read gate). With the option off the layer refuses it as not supported.
- **Tails.** UnlockDevice and UserData (when their options are on) carry their bytes in a tail of at most `TailMaxBytes` (48) bytes. The stack's payload has to hold a whole body with its tail, and `Device.h` checks that at compile time.

### Not carried over

- No transfer CRC: the frame CRC-16 of the stack checks each packet, and Finalize checks the image.
- No hash command and no write or read position commands: the host does not use them over VUB.
- The sink's Finish is a no-op. A plain FLASH loader pads an unaligned last write itself; an AES loader in ECB or CBC needs whole blocks, which the host pads as it does today.

### Restarts without sessions

The bootloader's Reliable is sessionless (`Sessionless()`, see [Reliable](../../../Common/Protocols/VUB/Layer/Reliable#without-sessions)), so a restart is not reported to the host the way a session would report it. Three consequences hold, and the tool is built around them:

- **A resent request after a device reboot runs again.** The rebooted device has no memory of the requests it passed up before the reboot, so a copy of one of them that arrives after the reboot is passed up and run again. The tool never has two requests open at once: each request waits for the previous one's final (the flash procedure is strictly sequential). So a copy of an Erase is resent only while that Erase is still open, which is before any upload of the run. On an in-order link a copy in flight arrives before the packets that follow it, so the duplicate erases again before the upload starts, never after it. A device reboot during the run breaks it: the upload state is lost, and the host's open request ends with `reset` (restart detected) or `timeout` (not detected). Either way the procedure fails and starts again from Erase.
- **A host restart can be taken for an acknowledgement of an old run.** The host starts each run with `SetStart` and a random number. Packets of the old run still on the link may then acknowledge a packet of the new run that has the same number. The chance is about `window / 2^16` (4 in 65536 for the window of 4) per host restart.
- **A device reboot during the procedure makes the tool restart the procedure.** The tool does not resume a flash after a reboot: it reports the failure and starts again from Erase.

### Links

Every link of the bootloader carries the same byte stream: the frames of the chain, which is `VUB::Requests` over `VUB::ReliableOf<96, 4>` (sessionless, three retries, 200 ms, window 4), the CRC-16 and `VUB::Cobs`. Serial, USB CDC and BLE differ only in how the bytes move. A bootloader that does not use a link does not link its code.

- **BLE.** `BLEVubCommunication<>` (`Utilities/Bootloader/Communication/BLEVubCommunication.h`) registers the bootloader's GATT before the radio starts: service `4242`, RX `4243` (write and write without response) and TX `4244` (notify). It owns a `VUB::BleLink` over those characteristics and advertises the service. The chunks are 20 bytes, with no header and no acknowledgement of their own, since Reliable does the delivery. The setup order is `RegisterService()`, then `ble.SetParameters()`, then `StartAdvertising()`, then the stack's and the class's `Process()` in the loop.
  - `Process()` restarts the advertising after each disconnect, on every port. The nRF8001 stops advertising at a disconnect, and the ESP32 port does not restart it.
  - The class sends no reset signal of its own. A connect and a disconnect reach the stack through the link's `ConnectionIsPeer` trait, which closes an open upload with `reset` and drops the peer's held packets, while an erase runs to its end. A failed outgoing message is a request that Reliable gave up on, and it ends with its result. A receive reset is Reliable's sequence check.
  - The nRF8001 is tested end to end: an upload with the chip out of data credit in the middle of the stream still finalizes (`Utilities/Bootloader/.test/unit/TestBootloaderVubNrf8001.cpp`).
- **USB.** A composition, with no class of its own. The device's stack is the chain above over `VUB::CdcLink` of the application's CDC function. CDC-ACM is the link of the tool's `cdc` transport, so it is the link here. `VUB::BulkLink` takes the same chain for a vendor bulk pair, if a product needs it. The link's packets are 128 bytes, so the 96-byte payload and its headers fit.

```cpp
using BootloaderUsbFunction = CdcAcmFunction<512, 256, 2>;
using BootloaderUsbLink = VUB::CdcLink<BootloaderUsbFunction, 128>;
BootloaderUsbLink usbLink(usbCdc);   // usbCdc: the application's CDC function, built from its USB descriptors

// The stack of the Quick Start, with the CDC link in place of the BLE link (TestBootloaderVubCdc.cpp runs it).
using BootloaderUsbStack = VUB::Stack<+[]() {
    return VUB::Builder()
        .SendQueue(4)
        .Layer<VUB::Requests<BootloaderCommandsOf<DefaultOptions>, DeviceHandlersOf<MyBootloader, bootloader>>>()
            .Tickets(DefaultOptions.tickets).AnswerPing(16).Transfers(1).PartBytes(TransferPartBytes)
        .Layer<VUB::ReliableOf<96, 4>>().Sessionless().Retries(3).TimeoutMs(200).Window(4)
        .Transform<VUB::Crc<Checksum::Crc16Modbus>>()
        .Framing<VUB::Cobs>()
        .Link<BootloaderUsbLink>()
        .MaxPayload(96)
        .ReceiveRing(1024)
        .OnReceive<&OnPacket>()
        .Clock<&BoardClockUs>();
}>;

BootloaderUsbStack usbStack(usbLink);

void BootloaderLoop(uint32 nowMs) {
	usbStack.Process();                  // polls the CDC link, then sends what is queued
	BootloaderDevice::Process(nowMs);    // the erase, its interims, and the scheduled Start or Reset
}
```

The composition is compiled and run in `TestBootloaderVubCdc.cpp` with a double that has the members of `CdcAcmFunction` that a link uses. The real function needs a USB descriptor layout, which the unit tests of the bootloader do not build.

## Host Tests

The PC tests of the bootloader are in `.test/unit`. They compile the real `FLASHBootloader`, `AESFLASHBootloader` and `Device`
classes with g++ and replace only `VHAL.h`, with a simulated clock and an in-memory NOR flash. Run them with `./test.cmd Bootloader`.
The same label runs the end-to-end suite of the `.tool` folder, which drives the device simulator over VUB.

Seven programs with 884 checks cover the bootloader (the counts of the run on 2026-12-12):

| Program | Checks | Covers |
|-|-:|-|
| `TestBootloaderVub` | 767 | The commands over VUB Requests on a COBS line (sessionless Reliable, CRC-16): the device's handlers, the option sets, the tickets and the busy rules, and the core's image rules |
| `TestBootloaderVubBle` | 27 | The same device over a `BleLink` on one fake connection: a disconnect of the peer closes its open upload and erase |
| `TestBootloaderVubNrf8001` | 18 | The BLE class over the nRF8001 adapter on its fake chip, with the chip out of data credit in the middle of an upload |
| `TestBootloaderVubCommunication` | 34 | `BLEVubCommunication`: the GATT it registers, the advertising it runs, and an upload and an erase over its link |
| `TestBootloaderVubCdc` | 13 | The device over `VUB::CdcLink`: an erase, an upload and a finalize |
| `TestSimulatorVub` | 18 | The simulator's device stack over an in-process line |
| `TestGoldenVectors` | 7 | The committed vectors of `.tool/test/vectors/bootloader.json` against the stack's output for the fixed script |

These tests prove the device on the PC only. Flash timing, the word programming of a real flash, the read-out protection of a
real device, interrupts and the transports on hardware are not covered by them.

## Size

`Bootloader.size.Size` (`.test/size/Size.cmake`) measures the bootloader image at -Os on a Cortex-M4 and a Cortex-M0+, with the
ARM compiler, in bytes of text and RAM (data plus bss). Each row is a probe minus its baseline, and the baseline is the loop over
the same kind of transport with nothing on it: `SizeBaselineVub` for the stream rows, `SizeBaselineVubBle` for the BLE row and
`SizeBaselineRaw` for the whole-image row. So the transport's own code cancels, and a row is the device and the bootloader on that
transport. The probes link the loaders with a stub flash and stub transports. Run it with `./test.cmd -R "Bootloader\.size\.Size"`.

| Case | Baseline | M4 text | M4 RAM | M0+ text | M0+ RAM |
|---|---|---:|---:|---:|---:|
| FLASHBootloader over VUB over BleLink, default options, sessionless | VUB transport over BleLink | 10408 | 964 | 10964 | 964 |
| FLASHBootloader over VUB, default options | VUB transport | 10600 | 968 | 11232 | 968 |
| FLASHBootloader over VUB, all commands | VUB transport | 14288 | 1768 | 15020 | 1768 |
| FLASHBootloader over VUB, default options, whole image | raw link | 11848 | 2952 | 12896 | 2952 |

The stream rows' baseline is `SizeBaselineVub`: the same stub stream link, the sessionless Reliable (`Sessionless()`, so no sync, boot value or tag), CRC-16 and COBS, with no Requests layer and no bootloader. The default row (10600 bytes of M4 text) is the device's Requests layer with the required commands, the upload sink, and the core, over the same transport. The all-commands row adds Read (the download and its flash source), UnlockDevice and UserData: 3688 bytes of M4 text and 800 bytes of RAM more, and 3788 bytes more of M0+ text.

The whole-image row is the default image against `SizeBaselineRaw`, the raw link with nothing on it, so the transport counts: the COBS, CRC-16 and Reliable code, with the Requests layer and the bootloader. It is the figure for the whole VUB image.

The VUB-over-BLE row subtracts `SizeBaselineVubBle`, the same transport over `BleLink` on a stub BLE adapter (`SizeBleAdapter.h`), so the link cancels and the row is the Requests layer and the bootloader, with the sessionless chain.

## API Reference

### Enums

**Command** -- `uint8` command codes (see [Command table](#command-table)).

**BootloaderStatus** -- `uint8` status codes (see [Status Codes](#status-codes) table).

**State** -- `uint8` values sent by `GetStatus`: `Idle = 0`, `Receiving = 1`, `Processing = 2`, `Error = 3` (see [States](#states)).

**ResultStatus** -- general result type of the virtual methods and of `ICommunication` (for example `ok`, `inProgress`, `busy`, `error`, `invalidParameter`, `accessError`, `notSupported`).

### Structs

| Struct | Fields | Description |
|-|-|-|
| `FirmwareHeader` | `crc32`, `size` | 8-byte firmware validation header (little-endian in the `Finalize` payload) |

### GetStatus Response

`GetStatus` answers 8 bytes. The layout is a packed struct with all bytes zero-initialised, so no stack contents leak:

| Offset | Size | Field |
|-|-|-|
| 0 | 1 | `state` (`State` value) |
| 1 | 3 | `reserved` (always `0`) |
| 4 | 4 | `bytesReceived` (little-endian on the ARM targets) |

`bytesReceived` counts the bytes accepted into the image since the last `Erase` or `SetInitializationVector`.

### GetInfo Response

`GetInfo` answers 20 bytes (`InfoReply`), little-endian:

| Offset | Size | Field |
|-|-|-|
| 0 | 8 | `bootloaderVersion` |
| 8 | 4 | `memoryStart` |
| 12 | 4 | `memorySize` |
| 16 | 1 | `protectionLevel` (`0` Level0, `1` Level1, `2` Level2, `255` unknown) |
| 17 | 1 | `accessDenied` (`0` allowed, `1` denied) |
| 18 | 1 | `cipher`: `0` none/unknown, `1` AES-ECB, `2` AES-CBC, `3` AES-CTR. The key size is not reported |
| 19 | 1 | `commands`: the optional-command bits (see [getInfo's bit field](#getinfos-bit-field)) |
