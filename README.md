<p align="center">
  <img src="assets/logo.svg" alt="PaperGraphCalc" width="480">
</p>

# PaperGraphCalc

A graphing calculator for the M5Stack PaperS3 (ESP32-S3 with a 960×540
e-paper display), ported from my own
[Plotter-Z](https://github.com/anderain/Plotter-Z). The shared application
layer also runs on an SDL2 desktop simulator.

## Links

- Get the firmware: [Release](https://github.com/anderain/PaperGraphCalc/releases) | [M5Burner](https://burner.m5stack.com/39CQUU)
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
- **Program** — Interpreter-Z editor and runner. Open, create and save `.iz`
  programs on the SD card, edit them on-screen, and run them on a 160×160
  canvas with `Run/Stop`. Sample scripts are in `iz_samples/`; see the
  [Interpreter-Z guide](app/plotter/interpreter-z-guide.md) for the language.
- **Menu / Info / Settings** — App launcher, device and battery information,
  history clearing, saved-state deletion, and power-off.

## Calculus functions

The calculator and expression editors support numerical calculus directly in
formulas. The first argument is the bound variable; use one of the variables
already available in the current expression (for example `x`).

| Function | Syntax | Meaning |
|---|---|---|
| Integral | `int(x, a, b, expr)` | Definite integral of `expr` with respect to `x`, from `a` to `b` |
| Derivative | `dif(x, a, expr)` | Derivative of `expr` with respect to `x`, evaluated at `x = a` |
| Sum | `sum(x, a, b, expr)` | Sum of `expr` for integer `x` from `a` to `b` |
| Product | `prd(x, a, b, expr)` | Product of `expr` for integer `x` from `a` to `b` |

Examples:

```text
int(x, 0, pi, sin(x))   ≈ 2
dif(x, 0, sin(x))       ≈ 1
sum(x, 1, 10, x)        = 55
prd(x, 1, 5, x)         = 120
```

`int` uses adaptive numerical integration. `sum` and `prd` round the bounds
inward to whole numbers and report `Series timeout` if the range is too large;
`int` reports `Integration timeout` if it cannot converge.

> **Note:** Evaluation uses single-precision floating point and numerical
> algorithms, so results are approximations rather than exact values. For
> example, `int(x, 0, pi, sin(x))` may return `2.000017` instead of exactly
> `2`. Treat the last digits of `int` and `dif` results as approximate.

## License

MIT. See [LICENSE](LICENSE), [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md),
and [LICENSES/](LICENSES/) for third-party components and additional license texts.

## Acknowledgements

High-refresh display solution from [PaperBoy](https://gitlab.com/zephray/paperboy).
