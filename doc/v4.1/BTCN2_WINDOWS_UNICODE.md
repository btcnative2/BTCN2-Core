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
