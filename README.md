![uScrobbler logo](logo-wide.svg)

A clean, modular C scrobbler built with [`tsoding/nob.h`](https://github.com/tsoding/nob.h).

Pick one **source** (where playback events come from), one or more **clients** (where scrobbles are sent), and a **target** platform — `nob` compiles only the selected modules into a tiny standalone binary.

## Modules

### Sources (`src/sources/`)
| Module | Platform | Description |
| --- | --- | --- |
| `yandex` | Linux / ARM / POSIX | Tails Yandex Station `maind.log` (including rotation & startup scan) and resolves track metadata (including UGC UUID tracks) via Yandex Music API |
| `smtc` | Windows | Reads active playback from Windows System Media Transport Controls (WinRT COM C ABI) |
| `mpris` | Linux | Reads active playback from D-Bus MPRIS2 players (`libdbus-1`) |

### Clients (`src/clients/`)
| Module | Protocol | Description |
| --- | --- | --- |
| `lastfm` | Last.fm API 2.0 | `track.updateNowPlaying`, `track.scrobble`, and interactive `-auth` session setup |
| `listenbrainz` | ListenBrainz API v1 | `playing_now` and `single` listen submissions |
| `tealfm` | ATProto (`fm.teal.alpha.*`) | Authenticates via `createSession`, writes `fm.teal.alpha.feed.play` scrobbles and `fm.teal.alpha.actor.status` now-playing |

## Building with `nob`

Bootstrap `nob` once with your host C compiler (`nob` automatically rebuilds itself when `nob.c` changes):

```sh
# Linux / macOS
cc -o nob nob.c

# Windows (MSVC Developer Command Prompt / vcvars64)
cl /nologo /Fe:nob.exe nob.c
```

Then build any combination of target + source + client(s):

```sh
# Yandex Station Mini (ARM-32 armv7-linux-gnueabihf GLIBC 2.4+): yandex + lastfm only
./nob --target=arm-glibc --source=yandex --client=lastfm
# (or shorthand preset)
./nob yastation

# Windows: SMTC + teal.fm
./nob --target=windows --source=smtc --client=tealfm
# (or shorthand preset)
./nob win-smtc-tealfm

# Windows: SMTC + Last.fm + ListenBrainz + teal.fm
./nob --target=windows --source=smtc --client=lastfm,listenbrainz,tealfm

# Linux: MPRIS + all clients
./nob --target=linux --source=mpris --client=lastfm,listenbrainz,tealfm
```

### ARM-32 (`arm-glibc`) Cross-Compilation

Place the ARM-32 glibc sysroot in `toolchains/armhf-2.21/` and `libssl.so.1.1` + `libcrypto.so.1.1` in `toolchains/arm-libs/` (both gitignored), and pass `--cc=<path-to-clang>` or set `SCROBBLER_ARM_CC`:

```sh
./nob yastation --cc=path/to/clang.exe
```

## Running

```sh
# Inspect which modules were compiled into this binary
./scrobbler -list

# Interactive Last.fm authorization (writes session key into config.json)
./scrobbler -config config.json -auth lastfm

# Dry-run without sending network scrobbles
./scrobbler -config config.json -dry-run

# Live run
./scrobbler -config config.json
```

See `config.example.json` for all supported keys. Every key can also be overridden via environment variables (`SCROBBLER_LOG_PATH`, `SCROBBLER_DRY_RUN`, `SCROBBLER_CA_PATH`, `YANDEX_TOKEN`, `LASTFM_API_KEY`, `LASTFM_API_SECRET`, `LASTFM_SESSION_KEY`, `LISTENBRAINZ_TOKEN`, `TEALFM_PDS`, `TEALFM_HANDLE`, `TEALFM_APP_PASSWORD`).

## Adding a New Module

1. **New source**: add `src/sources/<name>.c` exporting `const ScrobblerSource scrobbler_source_<name>` and emit events via `scrobbler_emit_now_playing` / `scrobbler_emit_scrobble`.
2. **New client**: add `src/clients/<name>.c` exporting `const ScrobblerClient scrobbler_client_<name>`.
3. Register it under `#ifdef SCROBBLER_ENABLE_*` in `src/core/registry.c` and wire the flag in `nob.c`.
