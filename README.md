# msh plugin for Eclipse Mosquitto

A plugin for Eclipse® Mosquitto™ 2.x that filters [Meshtastic®](https://meshtastic.org/) MQTT traffic.

> This site is not affiliated with or endorsed by the Meshtastic project.

The plugin limits the number of radio hops in Meshtastic
packets published over MQTT and reports traffic under `$SYS/meshtastic/#`.

## Quick start

From the repository root, initialize the schemas and build with Docker BuildKit.

```sh
git submodule update --init protobufs
docker build --pull --output ./dist .
```

The default target, `artifact`, exports only `dist/libmosquitto_msh_plugin.so`.
The builder uses headers matching `eclipse-mosquitto:latest`, runs CTest and
starts a temporary broker with external networking disabled for the MQTT,
WebSocket and TLS integration tests. Add `--no-cache` to rerun unchanged tests.

The binary targets Alpine Linux (musl) and the build architecture. Install
`protobuf-c` in the matching broker image and copy the module to
`/usr/local/lib/` for the configuration below. For glibc hosts such as Debian,
use the [native build](#build-the-plugin-on-linux).

## Configuration

The plugin disables both hop limiting and port filtering by default.
The example below enables
hop limiting and keeps port filtering disabled. Keep the options directly below the `plugin` directive
so Mosquitto passes them to the correct plugin.

```conf
plugin /usr/local/lib/libmosquitto_msh_plugin.so
plugin_opt_msh_stats_interval 10
plugin_opt_meshtastic_root_topic msh/#

plugin_opt_meshtastic_hops_enabled true
plugin_opt_meshtastic_hops_maxhops 0

plugin_opt_meshtastic_public_drop_invalid false
plugin_opt_meshtastic_public_channels LongFast,ShortFast,EdgeFastLow
plugin_opt_meshtastic_public_psks AQ==,WQ==

plugin_opt_meshtastic_portfilter_enabled false
plugin_opt_meshtastic_portfilter_ports 1,3,4,5,7,67,73

plugin_opt_meshtastic_positionfilter_enabled true
plugin_opt_meshtastic_positionfilter_precision_min 10
plugin_opt_meshtastic_positionfilter_precision_max 16

plugin_opt_meshtastic_meshmapfilter_enabled true
plugin_opt_meshtastic_meshmapfilter_precision_min 10
plugin_opt_meshtastic_meshmapfilter_precision_max 16
```

Restart Mosquitto after editing a mounted configuration.

### Packet handling

1. **Check the topic.** Only the configured root and its descendants enter
   the plugin. `msh` and `msh/#` both match `msh/US` and exclude `msh-other`.
2. **Validate the envelope.** Drop empty publishes (including retained-message
   clears), raw packets, JSON and malformed protobufs under the root. A
   `ServiceEnvelope` needs a nonempty `channel_id` and a packet containing
   either encrypted bytes or decoded data with a port number from 1 to 511.
3. **Limit hops on all channels.** When `hops_enabled` is true, cap existing
   hop counts at `hops_maxhops` (0 through 7). Lower counts stay unchanged.
   A zero cap also clears `hop_start` so receivers don't infer radio hops
   from the original starting limit. Nonzero caps preserve `hop_start`.
   Disabling this step leaves validation and public filtering active.
4. **Select public channels.** Match the envelope's channel name against
   `public_channels`, a case-sensitive comma-separated list or `*` for all.
   Other channels pass through with the hop cap applied, except for map
   reports on `/2/map/` topics, which also receive the precision check.
5. **Inspect public data.** Use decoded packets directly. For encrypted
   packets, try `public_psks` in order. Supply Base64-encoded Meshtastic
   key indexes or 16-byte or 32-byte AES keys. Inspection leaves the original
   ciphertext intact. If no key yields usable data, `public_drop_invalid false`
   forwards the packet without content checks. Set it to `true` to drop it.
   This also applies to PKI-encrypted packets.
6. **Filter by port.** With `portfilter_enabled true`, only application
   port numbers in `portfilter_ports` (1 through 511) pass.
7. **Filter positions.** With `positionfilter_enabled true`, drop malformed
   `POSITION_APP` payloads and those outside the inclusive precision range
   (10 through 16 bits by default, configurable from 0 to 32). An absent
   `precision_bits` field reads as zero.
8. **Filter MeshMap reports.** `meshmapfilter_enabled` independently controls
   checks on `MapReport.position_precision` (port 73). Set
   `meshmapfilter_precision_min` and `meshmapfilter_precision_max` to an
   inclusive range within 0–32 bits. The defaults are 10 and 16, even if
   you change or disable the ordinary position filter. On topics such as
   `msh/EU_868/FI/2/map/`, this applies even when the node's primary channel
   is private. Encrypted reports can only be checked with a matching key.

To reject messages encrypted with an unexpected key on public channels,
list those channels explicitly and set `plugin_opt_meshtastic_public_drop_invalid true`.
The broker warns at startup if you combine this setting with `*` because
it also drops private traffic that the public keys cannot decrypt.

AES-CTR does not authenticate plaintext. The plugin recognizes decrypted
data by decoding a protobuf `Data` message with a port number from 1 through
511. This check cannot prove which key was used. Position filtering checks
the reported precision and does not rewrite coordinates.

## Statistics

Subscribe explicitly to `$SYS/meshtastic/#` with a client that has read access.
The plugin publishes retained decimal counters at startup and updates only
values that change. Counters reset when the plugin starts. Disabling publication
can leave previously retained values on persistent brokers.

| Topic | What it counts |
| --- | --- |
| `$SYS/meshtastic/messages/received` | Inbound publishes under the configured root, including empty payloads |
| `$SYS/meshtastic/messages/filtered` | All publishes dropped by the plugin, counted once each |
| `$SYS/meshtastic/filtered/portnum` | Drops by the application port allowlist |
| `$SYS/meshtastic/filtered/position_precision` | Malformed or out-of-range position reports rejected by the precision filter |
| `$SYS/meshtastic/filtered/map_precision` | Malformed or out-of-range MeshMap reports rejected by the precision filter |
| `$SYS/meshtastic/psk/default` | Encrypted packets decoded with any configured public PSK |
| `$SYS/meshtastic/psk/unknown` | Encrypted packets for which none of the attempted public PSKs yielded usable data |
| `$SYS/meshtastic/bytes/received` | Payload bytes for those publishes, excluding MQTT headers and topics |
| `$SYS/meshtastic/hop_limit/modified` | Publishes where the plugin changed `hop_limit`, `hop_start`, or both |
| `$SYS/meshtastic/hop_limit/malformed` | Invalid envelopes or malformed hop fields |

The three reason counters record the first content filter to reject each
publish. The filtered total also includes empty payloads, invalid envelopes
and strict decryption failures. PSK counters count each inspected packet
once regardless of whether it passes. They exclude plaintext packets,
PKI packets and traffic that bypasses key checks.

Traffic totals include all channels and payload formats under the root.
These totals include dropped messages. Hop changes are counted before
public filtering. Set `plugin_opt_msh_stats_interval` to 1 through
86400 seconds between updates, or 0 to disable publication.

## Build the plugin on Linux

Install CMake 3.16+, a C11 compiler, a build tool, Mosquitto 2.x headers
and the protobuf tools. On Debian 12, use the following packages.

```sh
sudo apt-get install build-essential cmake pkg-config libssl-dev libcjson-dev mosquitto-dev libmosquitto-dev \
  protobuf-compiler libprotobuf-dev python3-protobuf protobuf-c-compiler libprotobuf-c-dev
```

Initialize the submodule as described in [Quick start](#quick-start).
The Python 3 interpreter selected by CMake must have `google.protobuf` installed.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
(cd build && ctest --output-on-failure)
```

For headers outside the standard search paths, add
`-DMOSQUITTO_INCLUDE_DIR=/path/to/mosquitto/include` to the configure command.

To load the module in an existing broker, add the following line to its
configuration using the absolute path to the built file, then restart it.

```conf
plugin /absolute/path/to/build/libmosquitto_msh_plugin.so
```

## Third-party dependencies

- [OpenSSL](https://openssl-library.org/) provides AES-CTR through libcrypto.
- [Eclipse Mosquitto](https://github.com/eclipse-mosquitto/mosquitto)
  provides the broker and plugin API. The Docker build uses unmodified upstream source.
- [Meshtastic protobufs](https://github.com/meshtastic/protobufs) supplies the
  MQTT schema and its imports through the pinned [submodule](protobufs).
- [Protocol Buffers](https://github.com/protocolbuffers/protobuf) provides
  `protoc`, descriptor definitions and the Python build-time tools.
- [protobuf-c](https://github.com/protobuf-c/protobuf-c)
  ([BSD-2-Clause](https://github.com/protobuf-c/protobuf-c/blob/v1.4.1/LICENSE))
  generates the C bindings. The plugin links dynamically to `libprotobuf-c`
  (`libprotobuf-c1` on Debian 12).

CMake generates `.pb-c.c` and `.pb-c.h` files under the build directory's
`generated/` folder. Keep these files out of Git. For Debian 12's protobuf-c
1.4.1, a [build helper](cmake/prepare_descriptors.py) exposes proto3 optional
fields as single-field `oneof` groups in an intermediate descriptor set.
This preserves field presence without editing the submodule. The plugin
uses generated field descriptors to locate wire tags and edits hop limits
in place to preserve the rest of each packet.

## Trademarks

Eclipse® and Mosquitto™ are trademarks of Eclipse Foundation AISBL.

Meshtastic® is a registered trademark of Meshtastic LLC. Meshtastic software
components are released under various licenses, see [GitHub](https://github.com/meshtastic)
for details. No warranty is provided - use at your own risk.

## License

Copyright © 2026 Tero Korpela.

The original code, documentation, and build files in this repository are
licensed under the [GNU General Public License, version 3 only](LICENSE)
(`GPL-3.0-only`). This software comes without warranty.

Third-party dependencies retain their respective upstream licenses.
See [Third-party notices](THIRD_PARTY_NOTICES.md) for license details and upstream links.
