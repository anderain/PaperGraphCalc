# Third-party notices

PaperGraphCalc is distributed under the MIT License (see `LICENSE`). It
contains or links against the following third-party components. Their
licenses remain in effect for the respective portions.

| Component | Copyright | License | Location |
|---|---|---|---|
| Plotter-Z core (`formula-z`, `evaluator-z`, `interpreter-z`, `renderer-z`, `common`, `hybird_6x8.h`, `samples.h`) | Copyright (c) Kuki Himekawa | MIT | `app/plotter/` |
| Modos Smooth Graphics (MSG) | Copyright (c) 2026 Wenting Zhang | MIT | `fw/main/msg/` |
| Tom Thumb 4x6 font (re-encoded as `tom_thumb_4x6.h`) | Copyright (c) 2010 Robey Pointer; derived from a font by Brian Swetland | MIT / CC0 (this project uses MIT) | `app/plotter/tom_thumb_4x6.h` |
| ESP-IDF | Copyright (c) Espressif Systems (Shanghai) CO LTD and contributors | Apache-2.0 | build dependency |
| FreeRTOS / Amazon FreeRTOS kernel | Copyright (c) Amazon.com, Inc. or its affiliates | MIT | ESP-IDF component |

ESP-IDF also bundles components under other permissive licenses (BSD, ISC,
MIT, Apache-2.0, Unlicense). Their notices are shipped with the ESP-IDF
source tree used to build the firmware.

## MIT License

The components marked MIT above are licensed under the following terms:

```text
Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

Copyright notices for the MIT components:

- Plotter-Z: Copyright (c) Kuki Himekawa
- MSG / Modos Smooth Graphics: Copyright (c) 2026 Wenting Zhang
- Tom Thumb: Copyright (c) 2010 Robey Pointer

## Apache License 2.0

ESP-IDF is licensed under the Apache License, Version 2.0. A copy of the
license is provided in `LICENSES/Apache-2.0.txt` and at
<https://www.apache.org/licenses/LICENSE-2.0>.

## Tom Thumb attribution

Tom Thumb is a 4x6 bitmap font by Robey Pointer, based on a 4x6 font by
Brian Swetland. It is available under MIT, CC0, or CC-BY 3.0; this project
uses it under the MIT License. The glyph data in `tom_thumb_4x6.h` is a
re-encoding of the BDF glyphs into a 203-glyph C array covering
U+0020..U+00EA.
