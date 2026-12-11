# vboot

Command-line host tool for the VHAL bootloader: AES key files, firmware packages (plain or encrypted), flashing over
Bluetooth LE or other pluggable transports, image conversion and factory images. A device simulator built from the
bootloader sources is included for testing without hardware.

Documentation: [`.wiki/Common/Utilities/Bootloader/.tool/README.md`](../../../../.wiki/Common/Utilities/Bootloader/.tool/README.md)
(also on the documentation site under Utilities, Bootloader, `.tool`).

## Install

Node.js 24 or newer. TypeScript runs directly in Node, there is no build step.

```
npm install
npm link            # optional: puts "vboot" on the PATH, otherwise use "node src/cli.ts"
vboot --help
```

## Quick start

```
vboot key generate -o app.key
vboot key c-array app.key --name firmwareKey       # for the bootloader build
vboot pack app.elf -o app.vbp --key app.key
vboot flash app.vbp --start
```

## Development

```
npm run check        # type check
npm run sim:build    # build the simulator (needs g++ with C++23)
npm test             # unit tests
npm run test:e2e     # end-to-end tests against the simulator (needs sim:build first)
npm run vectors:build  # rewrite test/vectors/bootloader.json from the C++ stack (needs g++)
```

Layout: `src/vub` (the VUB stack: COBS, CRC-16, the sessionless Reliable, the requests and the transfers),
`src/protocol` (the bootloader's commands, the client and the flash procedure), `src/transport` (one folder per transport,
registered in `src/transport/transports.ts`; `csp` is the old packet protocol, unused until it is removed), `src/image` and
`src/crypto` (ELF, Intel HEX, packages, keys, AES), `src/commands` (the CLI), `test` (the tests; `test/vectors` holds the
golden vectors of the C++ stack, and `test/support` a device for the client tests). The simulator is in the module's `.test` folder.
