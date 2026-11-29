# Noodle

Float your ideas in space around a central thought.

Noodle is a mind-mapping canvas for GNOME, made with a writer in mind --
freeform like a pinboard of notes rather than a forced tree. Ideas sit on
shells around the core thought you focus; associations are glowing threads;
mixes of ideas land between the ideas they come from. Zoom into containers,
fly along threads, and see the rest of your thinking in the distance.

**Status:** early development.

## Build

```bash
# build.sh checks the dependencies and installs any that are missing
# (sudo dnf on Fedora, sudo apt on Ubuntu). By hand, Fedora:
#   sudo dnf install gtkmm4.0-devel spdlog-devel libepoxy-devel glm-devel glib2-devel cmake gcc-c++ ninja-build
./build.sh
./build/noodle_selftest
./build/noodle
```

## Install

```bash
./install.sh            # ~/.local
./install.sh --system   # /usr/local
./uninstall.sh          # remove exactly what was installed
```

## License

MIT -- see [LICENSE](LICENSE).
