# Meshtastic Mosquitto Plugin

A starter project for a Mosquitto broker plugin using the version 5 plugin API.
The initial plugin exposes the required API entry points but does not yet
register callbacks or implement Meshtastic-specific behavior.

## Requirements

- Mosquitto 2.0 or newer development headers (`mosquitto_plugin.h`)
- CMake 3.16 or newer
- A C11 compiler

## Build

```sh
cmake -S . -B build
cmake --build build --config Release
```

The build produces a shared library in `build`. Use the generated library path
for your operating system in the broker configuration.

## Load in Mosquitto

Copy [mosquitto.conf.example](mosquitto.conf.example), replace the example
library path with the absolute path to the built library, and pass that file to
Mosquitto:

```sh
mosquitto -c /path/to/mosquitto.conf
```

The plugin currently provides the required version, initialization, and cleanup
entry points. Add event callbacks in `mosquitto_plugin_init` when implementing
the plugin's behavior.
