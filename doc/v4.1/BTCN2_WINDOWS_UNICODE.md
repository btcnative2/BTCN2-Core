# Windows Unicode paths

The Windows packaging process enables the bundled Tor process's UTF-8 active
code page through its embedded application manifest. This fixes the bundled
Tor's ANSI path handling when Windows profile, application, GeoIP or data paths
contain non-ASCII characters. It does not change the user's system locale.

The setting requires Windows 10 version 1903 or newer, or Windows 11. Older
Windows releases do not provide this UTF-8 process setting. ASCII paths remain
a workaround on those systems; full Unicode support there is not claimed.

Mining Studio and Background Miner prepare a new Tor distribution copy before
generating their checksum manifests. Qt's embedded-Tor build prepares its own
copy in the build directory. Existing Tor manifest settings are preserved.
The packaging helper requires the Windows SDK manifest tool (`mt.exe`) and
refuses to modify a signed upstream binary. Distribution copies remain unsigned.
Upstream Tor files, existing data directories and Tor identities are retained.

Standalone Qt extracts embedded Tor into a cache directory named by the SHA-256
of its complete runtime (executable and GeoIP files). A new runtime can coexist
with a Tor executable still in use by an older Qt process. The old cache is not
overwritten or deleted, and Tor identity/state storage is unchanged. Extraction
errors identify the failed file or directory rather than only showing a generic
startup error.

The cache regression test, `contrib/dna/check-qt-tor-cache.py`, starts an isolated
legacy Tor with external networking disabled, opens standalone Qt with automatic
Tor enabled and a Unicode DNA regtest datadir, checks all extracted resources,
and checks that a restart reuses the same cache. It requires an existing different
legacy runtime and does not stop the host's Tor or mainnet node.

Example check using an already prepared distribution:

```powershell
py -3 contrib/dna/test_tor_unicode.py `
    --tor 'C:\package\tor\tor.exe' `
    --geoip-dir 'C:\package\tor\data'
```

The test uses isolated scratch directories and disables Tor network access. It
checks executable/data/GeoIP paths, the advertised cookie path and real control
authentication for several scripts, spaces, punctuation and emoji. It does not
prove support for every Windows locale, older Windows release or arbitrarily
long path. Windows-invalid filename characters remain invalid.

The fix does not address unrelated onion-route timeouts or validate ASIC/pool
compatibility. No consensus, wallet format or mining rule is changed.
