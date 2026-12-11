# Embedding BTCN2 Web V0.8.9 in Qt

The Windows Qt build can include the complete [BTCN2 Web V0.8.9 source](https://github.com/btcnative2/BTCN2-Web/tree/feature/v0.8.9-qt-embedded). Build that repository with `Build-Windows.cmd`, then configure Core with `-DBTCN2_EMBED_WEB_DIR=<absolute path to dist/BTCN2-Web>`. The directory must contain both `BTCN2-Web.exe` and `_internal`. Build the `bitcoin-qt` target with the usual Qt/MSVC toolchain. The embedded Web runtime is optional; builds without the CMake option keep the existing sidecar launcher behavior.

On startup, Qt extracts the embedded files to the selected network datadir under `Web/0.8.9`. It compares existing files by SHA-256 and writes changed files atomically. A versioned directory avoids overwriting a running Web executable. The **BTCN2 Web** toolbar button starts the extracted launcher with the node's RPC port and cookie path. RPC remains bound to loopback. Mining does not start until the user starts it in Web.

The executable is embedded in Qt, while the Web interface still opens in the default browser. Showing it as a Qt widget needs a browser engine and is not part of this change. No consensus or wallet format changes are introduced here.
