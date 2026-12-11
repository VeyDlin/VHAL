import { spawnSync, type SpawnSyncReturns } from "node:child_process";
import { mkdirSync } from "node:fs";
import path from "node:path";
import process from "node:process";


// The tool folder sits in VHAL/Common/Utilities/Bootloader/.tool, so VHAL is four levels up. The vector program is built the way the
// simulator is (build-sim.ts), and it writes the committed vector file of the tool's tests.
const toolDir: string = path.resolve(import.meta.dirname, "..");
const vhalDir: string = path.resolve(toolDir, "..", "..", "..", "..");
const simDir: string = path.resolve(toolDir, "..", ".test");
const buildDir: string = path.join(simDir, "build");
const vectorsDir: string = path.join(toolDir, "test", "vectors");
const isWindows: boolean = process.platform === "win32";
const exePath: string = path.join(buildDir, isWindows ? "vboot-vectors.exe" : "vboot-vectors");
const outputPath: string = path.join(vectorsDir, "bootloader.json");

const compilerArgs: string[] = [
    "-std=c++23",
    "-O1",
    "-Wall",
    "-Wextra",
    "-I",
    path.join(simDir, "shim"),
    "-I",
    path.join(vhalDir, ".test", "shim"),
    "-I",
    path.join(vhalDir, "Common"),
    "-I",
    path.join(vhalDir, "Periphery"),
    path.join(simDir, "vectors", "GenerateVectors.cpp"),
    path.join(vhalDir, "Common", "Utilities", "Crypto", "AES", "AES.cpp"),
    "-o",
    exePath
];

// Static on Windows, so the exe does not need the compiler's DLLs on PATH
if (isWindows) {
    compilerArgs.push("-static");
} else {
    compilerArgs.push("-lpthread");
}


function buildVectors(): number {
    mkdirSync(buildDir, { recursive: true });
    mkdirSync(vectorsDir, { recursive: true });

    const build: SpawnSyncReturns<Buffer> = spawnSync("g++", compilerArgs, { stdio: "inherit" });

    if (build.error !== undefined) {
        console.error(`error: cannot run g++: ${build.error.message}`);
        return 1;
    }

    if (build.status !== 0) {
        return build.status ?? 1;
    }

    const run: SpawnSyncReturns<Buffer> = spawnSync(exePath, [outputPath], { stdio: "inherit" });

    if (run.error !== undefined) {
        console.error(`error: cannot run ${exePath}: ${run.error.message}`);
        return 1;
    }

    return run.status ?? 1;
}


process.exit(buildVectors());
