# BTCN2 V4.2.0 Linux guide

Linux users build the Core daemon, CLI, wallet, and optional Qt client from source. The Windows Mining Studio is not a Linux runtime dependency.

## Build prerequisites

Install a C++ toolchain, CMake, Ninja or Make, pkg-config, and the dependencies described by the repository's normal build documentation. Use a fresh build directory and keep it separate from the data directory.

The repository includes the `vs2022-static` preset for Windows. Linux builds should use the repository's available Linux preset or the standard CMake configuration for the checked-out source. Do not copy a Windows build command into a Linux shell without checking the current preset and dependency configuration.

## Build

The exact target names and options are source-version dependent. Inspect the checked-out `CMakePresets.json` and use the normal project build flow. Before running a release binary, compare its checksum with the release manifest when an official Linux asset is provided.

## Run a node

Use a dedicated data directory for development. Mainnet uses the existing BTCN2 network identity and default P2P/RPC ports documented by the selected release. Keep RPC on localhost unless it is explicitly secured.

## Mining

The capacity-ticket mining RPC is `dnacapacitymine`. A Linux miner must follow the V4.2 ticket rules and verify that it is connected to mainnet rather than the isolated DNA regtest. The Windows standalone bridge is not required for CPU-only Linux development, and its V3 executable is not a Linux binary.

## Regtest

Use a separate directory and the isolated profile:

```text
-regtest=1 -dnaprivatetestnet=1 -dnarequirecapacityticket=1
```

Regtest observations are not evidence of mainnet activation or ASIC interoperability. Shut down the node cleanly before changing binaries or data-directory settings.
