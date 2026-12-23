# Sourced by the tests: no way to the real desktop, its D-Bus or its speakers, whatever a program tries.
# Clearing WAYLAND_DISPLAY isn't enough: libwayland then takes wayland-0 in XDG_RUNTIME_DIR. So that is an empty folder of its own.
alone=$(mktemp -d) || exit 1
chmod 700 "$alone"
trap 'rm -rf "$alone"' EXIT
export XDG_RUNTIME_DIR=$alone WAYLAND_DISPLAY=/nonexistent DBUS_SESSION_BUS_ADDRESS=unix:path=/nonexistent
export PIPEWIRE_REMOTE=none PULSE_SERVER=unix:/nonexistent ALSA_CONFIG_PATH=/nonexistent SDL_AUDIO_DRIVER=dummy
unset DISPLAY XAUTHORITY
