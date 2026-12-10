# Bulk Engine

The bulk transfer engine moves a byte stream over one bulk IN and one bulk OUT endpoint. It is shared by the vendor bulk function (`Class/Vendor`) and the CDC-ACM data interface (`Class/CDC`). The engine is `BulkEndpointEngine` in `Class/Common/BulkEndpointEngine.h`, and `BufferedBulkChannel` in `Class/Common/BufferedBulkChannel.h` is its ring-buffered data path.

The owning function gives the engine its two addresses at each session, and the two IN transfer buffers and the OUT buffer at construction. The functions' own pages are [Class/Vendor](../Vendor/README.md) and [Class/CDC](../CDC/README.md).

## Packet Size per Speed

| Speed | Bulk packet | Allowed by USB 2.0 section 5.8.3 |
|-------|-------------|----------------------------------|
| Full speed | 64 bytes (`BulkEndpointEngine::FullSpeedPacketSize`) | 8, 16, 32 or 64 |
| High speed | 512 bytes (`BulkEndpointEngine::HighSpeedPacketSize`) | 512 only |

The session takes its packet size in `BeginSession()` from `USBDeviceContext::Speed()`, the speed the device enumerated at from the last bus reset. A context that reports no high-speed port gives `Full` (the default), so a function on such a port runs exactly as before. The packet size is used for the two endpoints it opens (`maxPacketSize`) and for the zero-length-packet rule.

A full-speed session is unchanged: 64-byte packets, and the stages are not checked.

## The High-Speed Stage Rule

At high speed, `BeginSession()` returns `notSupported` before it opens any endpoint when a stage does not hold whole 512-byte packets. A stage holds whole packets when its size is a non-zero multiple of 512 bytes. The rule applies to both IN stages and the OUT stage.

- An OUT stage smaller than 512 bytes, or not a multiple of 512, cannot receive a full packet, so the session is refused.
- An IN stage that is not a multiple of 512 is refused too, because a stage that cannot carry a whole packet is refused by the rule above. The full-speed path never checks its stages, since the templates make them whole 64-byte packets.

A function whose buffers cannot take a 512-byte packet is refused at high speed rather than growing its RAM. The [stream function](../Vendor/README.md#streaming-mode) and the [CDC-ACM function](../CDC/README.md) have a 64-byte OUT buffer and are refused. The buffered vendor function is accepted at high speed when its IN and OUT buffers are whole 512-byte packets: `PacketsPerTransfer` and `OutPacketsPerTransfer` both multiples of 8.

## Template Units

The `PacketsPerTransfer` and `OutPacketsPerTransfer` template parameters count units of 64 bytes, not packets. The buffer sizes are the same at both speeds, so the RAM does not change with the speed:

- A transfer buffer is `PacketsPerTransfer * 64` bytes. At full speed a transfer is that many 64-byte packets.
- At high speed a transfer is `PacketsPerTransfer / 8` packets of 512 bytes. The value must be a multiple of 8 for the session to open.
- An OUT buffer is `OutPacketsPerTransfer * 64` bytes. At high speed one packet is 8 units.

## The Zero-Length-Packet Rule

A run of IN data ends the same way at both speeds, with the packet size of the session:

- A count that is not a whole number of packets ends with a short packet.
- A whole number of packets ends with a zero-length packet only when the owner closes idle runs with one, and nothing is queued behind it.

At high speed, a stage of 512 bytes or 1024 bytes with nothing behind it is followed by a zero-length packet, and a 64-byte write is a short packet with no zero-length packet after it.

## Copy Chunks

`BufferedBulkChannel` copies its rings in chunks of `RingCopyBytes`, one of its template parameters. It defaults to `BulkEndpointEngine::FullSpeedPacketSize`, which is 64 bytes, at both speeds. Each chunk is one ring call and one critical section, and the chunk bounds the length of that section, which masks the interrupts. The default keeps the sections short on a full-speed part. A high-speed device may raise it to 512 bytes or to its stage size: a 4 KB stage then takes eight sections instead of sixty-four, each masking the interrupts for a longer copy. `RingCopyBytes` must be at least 1 and at most the TX and RX ring sizes. `VendorBulkFunction` and `CdcAcmFunction` take it and forward it. This is about the section's length, not about the bus packet.

## Stage Alignment

`BufferedBulkChannel`'s last template parameter, `StageAlignment`, is the alignment in bytes of its stage buffers: the IN buffers and the OUT buffer. It defaults to 1, the alignment the buffers have on their own, so nothing changes. It must be a power of two. A DMA port moves an aligned stage without a copy and copies packet by packet otherwise, which is slower. The ESP32-P4 buffer DMA family wants 64, its cache line: an OUT stage must start and end on one, and an IN stage must start on a 4-byte boundary, which 64 also gives. The cost is up to `StageAlignment - 1` bytes of padding before each aligned member, plus the object's alignment. `VendorBulkFunction` and `CdcAcmFunction` take it after `RingCopyBytes` and forward it.

## Limits

| Item | Value |
|------|-------|
| Packet size | 64 bytes at full speed, 512 bytes at high speed |
| IN stages | 2 |
| High-speed stage | A non-zero multiple of 512 bytes, both directions |
| Full-speed stage | Not checked; the templates make whole 64-byte packets |
