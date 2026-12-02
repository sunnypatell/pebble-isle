# changelog

all notable changes to this project are documented here. the format follows
[keep a changelog](https://keepachangelog.com/en/1.1.0/) and the project uses
[semantic versioning](https://semver.org/).

## [unreleased]

### added

- gx engine: toon-ramp lighting with soft terminator, inverted-hull outlines, procedural mesh builder,
  textures, billboards, blob shadows, 3d insets inside ui
- anti-aliased 2d layer with two baked typefaces (barlow ui, barlow condensed display), broadcast-style
  skewed bars, controller glyphs and player pointers
- wii remote input with a synthetic mode for test bots; scenes with fades; saves; particles; shared hud
- overlap-free world-anchored labels
- medals and studio unlocks progression
- headless dolphin test harness: hidden desktop, emulated sd scripts, efb screenshots, cpu-fault mapping
  via addr2line, and a real-wii frame budget
- homebrew channel packaging with licence and third-party notices
- source-available licence, notice and third-party notices

### fixed

- matrix corruption mid-match by using libogc's plain-c matrix math everywhere
- pal consoles now run at 60 hz when eurgb60 is allowed
