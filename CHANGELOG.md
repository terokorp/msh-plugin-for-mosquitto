# Changelog

## v1.0.1

### Fixed

- Fixed a traceroute issue where a nonzero hop cap could add unknown nodes
  to the route. The plugin now reduces a valid `hop_start` by the same amount
  as `hop_limit`, preserving the number of radio hops already traveled.
  For example, capping a direct MQTT packet from 7 to 1 no longer adds six
  unknown nodes.

No configuration changes are required. A zero cap still clears both hop fields.

## v1.0.0 - 2026-12-28

Initial release with hop limiting, port filtering, position and MeshMap
precision controls, and MQTT statistics under `$SYS/meshtastic/#`.
