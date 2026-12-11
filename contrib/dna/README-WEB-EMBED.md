# Embedding BTCN2 Web V0.8.9 in Qt

The Windows Qt build can include the complete [BTCN2 Web V0.8.9 source](https://github.com/btcnative2/BTCN2-Web/tree/feature/v0.8.9-qt-embedded). Build that repository with `Build-Windows.cmd`, then configure Core with `-DBTCN2_EMBED_WEB_DIR=<absolute path to dist/BTCN2-Web>`. The directory must contain both `BTCN2-Web.exe` and `_internal`. Build the `bitcoin-qt` target with the usual Qt/MSVC toolchain. The embedded Web runtime is optional; builds without the CMake option keep the existing sidecar launcher behavior.

On startup, Qt extracts the embedded files to the selected network datadir under `Web/0.8.9`. It compares existing files by SHA-256 and writes changed files atomically. A versioned directory avoids overwriting a running Web executable. The **BTCN2 Web** toolbar button starts the extracted launcher with the node's RPC port and cookie path. RPC remains bound to loopback. Mining does not start until the user starts it in Web.

Qt also starts a background update check on each launch when network activity is enabled and no explicit proxy or `-onlynet` restriction is set. The bundled Web updater reads the latest stable [BTCN2 Web GitHub release](https://github.com/btcnative2/BTCN2-Web/releases), downloads a complete Windows runtime asset, checks GitHub's SHA-256 asset digest and the included version/API marker, then installs it under `Web/<version>` and atomically selects it with `Web/current.json`. The toolbar uses the selected newer runtime on the next click. Network or verification failure keeps the bundled version. An active miner stays on its current backend until it is stopped and Web is reopened. This trusts the GitHub repository and its release permissions; the digest does not provide an independent publisher signature.

Set `-autowebupdate=0` to disable the startup check while keeping the node network active.

The executable is embedded in Qt, while the Web interface still opens in the default browser. Showing it as a Qt widget needs a browser engine and is not part of this change. No consensus or wallet format changes are introduced here.
