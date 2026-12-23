# Skipstone

Multi-tap delay VST3 with individually editable echoes. Path-traced UI (Blender Cycles).

![Skipstone](docs/screenshot.jpg)

## Install

Download `Skipstone-x.y.z-Setup.exe` from Releases and run it (64-bit Windows, VST3). Or unzip
`Skipstone.vst3` into `C:\Program Files\Common Files\VST3`. Then rescan plugins in your DAW.

## macOS

Universal build (Apple Silicon and Intel), macOS 11 or newer, AU and VST3. Built and checked by
GitHub Actions: open the latest **macOS** run under Actions and download `Skipstone-macOS`.

Run the `.pkg`. The build is not signed with an Apple developer account, so macOS blocks it the first
time: open System Settings, Privacy & Security, and press **Open Anyway**. Then rescan plugins.

These builds pass automated checks, but have not been tried in a DAW on a real Mac.

## Controls
- TIME: note length (SYNC on) or milliseconds (SYNC off). REPEATS: 1-16 echoes.
- Screen: drag a line = volume (drag across to paint). Numbered dot = echo on/off.
  C/L/R under a line = pan that echo. Wheel = 1.5 dB steps. Double-click = reset line.
- Screen chips: ALL, ODD, EVEN, SKIP 4TH, RISE, ALT L / R, RESET.
- BOUNCE (green): echoes speed up like a skipping stone.
- REVERSE (violet): echoes play backwards.
- CLIMB (pink): each echo jumps higher (fifth, octave, ...); INV makes them fall instead.
  All modes stack with each other.
- SWELL (orange): echoes keep their volume and the further ones melt into a long reverb-like
  wash. Its two knobs (LENGTH, WASH) stay dark until it is on. DECAY has no effect while SWELL
  is on. Works together with PING PONG.
- PING PONG: every echo alternates L/R (a line's own L/R wins). The screen splits: L lines rise
  out of the white line, R lines hang below it. DOUBLER on/off.
- SETTINGS: damp, low/high cut, drive, wobble, ping-pong width, duck, doubler
  amount/detune/spread/target, output.
- Knobs: drag up/down, Shift = fine, double-click = default. Drag window corner to resize.
- Right-click any knob, button or echo: the DAW's own menu (FL Studio: automation, link).

## Build
    python ui/gen_layout.py
    blender -b -P ui/render.py -- <abs path>/ui/raw
    python ui/post.py ui/raw assets
    cmake -S . -B build -G "Visual Studio 18 2026" -A x64
    cmake --build build --config Release --target Skipstone_VST3 SkipstoneTest
    build/SkipstoneTest_artefacts/Release/SkipstoneTest.exe [snapshot dir]

Rendered art is committed in `assets/`, so only CMake, Visual Studio and JUCE 9 are needed to
build; Blender only for changing the look. Point CMake at your JUCE checkout with
`-DJUCE_DIR=<path>` (default `../MetaTune/third_party/JUCE`). UI geometry lives in `ui/layout.py`.

## License

Copyright (C) 2026 deadlyAman. Licensed under the [GNU AGPL v3](LICENSE): use, change and share it
freely, but anything you distribute that is based on it must come with its source under the same
license. No warranty.

JUCE is not included. It is a separate project, dual-licensed (AGPLv3 or commercial).
