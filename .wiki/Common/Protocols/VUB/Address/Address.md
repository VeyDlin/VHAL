# VUB::Address

The address block sits between the layers above it and the hops below. It writes the header of each packet this node sends, reads the header of each packet it receives, and keeps the peer table: the index of each neighbour, and its address. The built-in block is `VUB::Address<Width, Entries, Ttl, Broadcast, Forward, Learn, TtlStart, IdleMs>`. Its options are template arguments. The chain builder's steps (`.Ttl()`, `.Broadcast()`, `.Forward()`, `.Learn()`, `.Idle(ms)`) choose them when the stack is wired; that mapping is not built yet.

Its contract is `VUB::CheckAddressBlock<Block>()` in `Address/Contract.h`. A block that lacks a required member fails with that member's message. The optional member `PortDown(uint8 port)` is detected with a `requires` check: the stack calls it when the link of that port goes down, ahead of clearing the port's routes. A block without it compiles and keeps no code for it. The contract is the only thing the stack needs from a block, so a user block written to it goes in the same place (`UserBlocks.h` in the tests has two).

## Header

All multi-byte fields are little-endian. Addresses are byte arrays; the first byte is the first on the wire. A packet starts with these fields, in order, and each is present only when its option is on:

| Order | Field | Bytes | Present when |
|---|---|---|---|
| 1 | flags | 1 | `Broadcast` |
| 2 | count | 1 | `Ttl` |
| 3 | destination | W | always (the value to match, for a mask) |
| 4 | source | W | always (this node's address; never all ones) |
| 5 | mask | W | the flags bit 0 is set |

The header is `2W + Ttl + Broadcast + (Broadcast ? W : 0)` bytes at most. A reserved flags bit (any bit above bit 0) refuses the packet. The count is the number of forwards still allowed; each forwarder takes one, and a packet with count 0 is not forwarded, though its destination still takes it. An own packet starts at `TtlStart` (16 by default). A forwarder lowers a received count to at most its own `TtlStart` before the hop, so a header cannot buy more hops than the forwarder's configuration allows.

## Receive verdicts

`Read` returns the verdict for one received packet:

| Verdict | Meaning |
|---|---|
| `own` | delivered up; the header is removed (`consumed`) |
| `forward` | not for this node; the stack forwards it, and nothing is removed (`consumed` 0) |
| `ownAndForward` | delivered up and forwarded: a broadcast or a mask match, at count above 0 |
| `ignore` | not for this node and not an error (another slave's packet on a shared line); not counted |
| `drop` | refused; counted as a layer error |

A packet for this node is delivered once and never forwarded. A source of all ones, or a source equal to this node's own address, is refused. With `Learn`, a packet for this node from an unknown source enters the table when there is room; a full table refuses the packet.

## The peer table

The table has `Entries` entries of `W` bytes. `Add` enters an address (a used address is `invalidParameter`; a full table is `busy`), `Remove` frees an entry, `PeerOf` and `AddressOf` convert between an address and its index, and `Own` and `SetOwn` read and set this node's address. `Expire` frees an entry that has been silent for `IdleMs`, one entry per call, and skips a peer that a layer above reports busy. An entry added by `Add` starts its idle time at the first `Expire` call, so it is not freed at once. The table holds no port: the route table, which says which link a peer's packets arrive on, is a separate part of the stack.

`Add(meta, in, out)` writes the header for `meta.peer`, with this node as the source, then the payload. A broadcast (`Reach::everyone`) needs `Broadcast`; a mask is not written by this block.

### Nodes and peer references

`VUB::Node<W>` is an address of `W` bytes: `VUB::Node<1>{{0x03}}`. `Peers()` returns the handle of the peer table. Its `Add(node)` enters a node and returns a `VUB::PeerRef<W>`; its `Forget(ref)` frees the entry the reference names. `Everyone()` is the all-ones target, and the block must have `Broadcast`.

A `PeerRef<W>` is the node's address with the index of its entry as a hint. A lookup takes the hinted entry when that entry holds the address; otherwise it searches the table by address; otherwise it returns `notFound`. A reference to a removed node is therefore refused even when another node takes its index, and a reference to a node that moved to another entry still resolves. The index 255 is no entry. At `W` 1 a reference is 2 bytes.

`VUB::Target<W>` is an alias of `PeerRef<W>`, the destination of a request.

## Not yet built

- The chain builder does not yet map its steps (`.Ttl()`, `.Broadcast()`, `.Forward()`, `.Learn()`, `.Idle(ms)`) to the template arguments; the arguments are written in the chain.
- The peer table is the block's; the route table, which says which port an address was heard on, is the stack's (`Address/Routes.h`), and the stack uses both.
