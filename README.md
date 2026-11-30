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
#   sudo dnf install ffmpeg-free     # run (not linked) to make the Space fly-through video
./build.sh
./build/noodle_selftest
./build/noodle
```

## The format, for other programs

`libs/noodlefmt` reads and writes a `.noodle` map on its own (C++20, no GTK) --
Folio links it. See [libs/noodlefmt/README.md](libs/noodlefmt/README.md).

## Install

```bash
./install.sh            # ~/.local
./install.sh --system   # /usr/local
./uninstall.sh          # remove exactly what was installed
```

## Open a map

```bash
noodle Mine.noodle      # a map is a .noodle folder
```

In Files, double-click the `map.noodlemap` file inside a map's folder
(every map saved since s015 has one) -- installed, it opens in Noodle.

## License

MIT -- see [LICENSE](LICENSE).
