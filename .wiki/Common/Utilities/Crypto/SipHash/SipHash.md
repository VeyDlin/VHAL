# SipHash

Header-only SipHash-2-4 keyed hash with a 64-bit result. It takes a 16-byte key and any message, and returns one 64-bit word. It is for
values that must not be predictable without the key, such as the initial sequence numbers and the ports of TCP.

## Table of Contents

- [Quick Start](#quick-start)
- [Features](#features)
  - [Hashing with a Key](#hashing-with-a-key)
  - [Keys and Messages](#keys-and-messages)
- [What It Is Not](#what-it-is-not)
- [API Reference](#api-reference)

## Quick Start

```cpp
#include <Utilities/Crypto/SipHash/SipHash.h>
#include <Utilities/DataTypes.h>
#include <array>

uint64 KeyedValue(std::span<const uint8, 16> key, std::span<const uint8> data) {
	return SipHash::Hash(key, data);
}
```

## Features

### Hashing with a Key

`Hash` takes the key as a span of exactly 16 bytes and the message as any span of bytes. The same key and message always give the same
result. A caller that keeps the key secret gets values that an observer cannot compute.

```cpp
#include <Utilities/Crypto/SipHash/SipHash.h>
#include <Utilities/DataTypes.h>
#include <array>

uint64 PortValue(std::span<const uint8, 16> secret, uint16 port) {
	std::array<uint8, 2> message = {
		static_cast<uint8>(port >> 8U),
		static_cast<uint8>(port & 0xFFU)
	};

	return SipHash::Hash(secret, message);
}
```

### Keys and Messages

The key is read as two little-endian words. The key must be random and kept secret: anyone who knows it can compute the same values. The
message has no length limit, and an empty message is valid.

```cpp
#include <Utilities/Crypto/SipHash/SipHash.h>
#include <Utilities/DataTypes.h>
#include <array>

uint64 EmptyMessageValue(std::span<const uint8, 16> key) {
	return SipHash::Hash(key, std::span<const uint8>());
}
```

## What It Is Not

SipHash is not a message digest and not a signature. Whoever knows the key can find two inputs with the same result. Its 64-bit result is
short for a message authentication code, so when a message must be authenticated, use [HMAC](../Hmac/Hmac.md). Use [SHA-256](../Sha/Sha256.md)
when a digest of public data is needed.

## API Reference

### Class `SipHash`

| Method | Signature | Description |
|---|---|---|
| **Hash** | `static uint64 Hash(std::span<const uint8, 16> key, std::span<const uint8> data)` | SipHash-2-4 of `data` under `key`, as the 64-bit word that the reference writes least significant byte first. |
