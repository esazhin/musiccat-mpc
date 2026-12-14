# Third-party code

## mpc-vst-liminal-amp (MIT)

`src/http.cpp` / `src/http.h` (HTTPS through the device's libcurl, loaded at run time), the SHA-256 in
`src/util.cpp`, and the web-server loop and LAN-address lookup in `src/app.cpp` are adapted from
[gmorb/mpc-vst-liminal-amp](https://github.com/gmorb/mpc-vst-liminal-amp) (`engine/http.cpp`, `engine/pkce.cpp`,
`engine/tone3000.cpp`). Changes: JSON POST and multipart upload, no redirects, a low-speed limit for long uploads.

    MIT License

    Copyright (c) 2026 the mpc-vst-liminal-amp contributors

    Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated
    documentation files (the "Software"), to deal in the Software without restriction, including without limitation
    the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and
    to permit persons to whom the Software is furnished to do so, subject to the following conditions:

    The above copyright notice and this permission notice shall be included in all copies or substantial portions of
    the Software.

    THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO
    THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
    AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF
    CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
    IN THE SOFTWARE.

## MPC Plugin SDK (MIT)

`external/mpc-sdk` (git submodule): [inmusic-software/mpc-plugin-builder-sdk](https://github.com/inmusic-software/mpc-plugin-builder-sdk),
pinned at SDK 1.1 (`c2a720c`).
