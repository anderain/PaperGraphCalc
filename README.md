<p align="center">
  <img src="assets/logo.svg" alt="PaperGraphCalc" width="480">
</p>

# PaperGraphCalc

A graphing calculator for the M5Stack PaperS3 (ESP32-S3 with a 960×540
e-paper display), ported from my own
[Plotter-Z](https://github.com/anderain/Plotter-Z). The shared application
layer also runs on an SDL2 desktop simulator.

## Links

- [Get the firmware](https://burner.m5stack.com/8WU63J)
- [Project website](https://papergraphcalc.siberian.moe/)

<p align="center">
  <img src="assets/poster.webp" alt="PaperGraphCalc poster" width="800">
</p>

## Modules

- **Main** — Calculator with an 8-slot history. Expressions are typeset with
  fractions, roots, powers, integrals, sums and products; results are
  evaluated by the Plotter-Z formula core.
- **Graph** — 2D plotter with four function slots, Cartesian and polar modes,
  pan/zoom gestures, and axis/grid toggles.
- **3D Graph** — Wireframe surface plotter with Cartesian `z=f(x,y)` or
  parametric `x/y/z(u,v)` definitions, touch camera controls, and
  box/axis/projection toggles.
- **Implicit** — Implicit function plotting with interval arithmetic on a
  160×160 canvas.
- **Window** — Editor for the sampling ranges and grid counts of X/Y/Z/U/V.
- **Menu / Info / Settings** — App launcher, device and battery information,
  history clearing, saved-state deletion, and power-off.

## License

MIT

## Acknowledgements

High-refresh display solution from [PaperBoy](https://gitlab.com/zephray/paperboy).
