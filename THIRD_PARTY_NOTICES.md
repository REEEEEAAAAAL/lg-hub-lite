# Protocol references

The HID++ command numbers, G502 X profile index behavior, memory descriptor,
profile field offsets and CRC convention were checked against libratbag commit
`8235b5bb6032dea15901ab58a8218956f4494d08`:

- https://github.com/libratbag/libratbag/blob/8235b5bb6032dea15901ab58a8218956f4494d08/src/hidpp20.c
- https://github.com/libratbag/libratbag/blob/8235b5bb6032dea15901ab58a8218956f4494d08/src/hidpp20.h
- https://github.com/libratbag/libratbag/blob/8235b5bb6032dea15901ab58a8218956f4494d08/src/hidpp-generic.c
- https://github.com/libratbag/libratbag/tree/8235b5bb6032dea15901ab58a8218956f4494d08/data/devices

The G502 X PLUS Millennium Falcon model IDs were checked against
https://openlogi.org/hidpp/model-ids . LIGHTSPEED receiver PIDs were checked against
https://github.com/pwr-Solaar/Solaar/blob/master/lib/logitech_receiver/base_usb.py .

The relevant upstream files carry the following permissive notice. This project
does not include the libratbag runtime or its macro implementation.

Device-information fields were also checked against Logitech's public HID++
0x0003 v1 specification (notably the active-link PID in firmware reply bytes
9–10): https://lekensteyn.nl/files/logitech/x0003_deviceinfo.html .
Raw device captures are kept locally and excluded from the source and portable distributions.

Read-only 0x8110 metadata and event framing were cross-checked against the
original protocol observation in libratbag issue
https://github.com/libratbag/libratbag/issues/1831 and the diagnostic implementation
notes in https://github.com/AprilNEA/OpenLogi/pull/2179 . Passive diagnostics leave
reporting alone. The guided DPI cycle regression temporarily starts and stops
button reports and reads DPI index notifications. The command and event numbers
were checked against the following protocol references. No source code from
these references is incorporated.

- https://github.com/cvuchener/hidpp/blob/master/src/libhidpp/hidpp20/IMouseButtonSpy.h
- https://github.com/cvuchener/hidpp/blob/master/src/libhidpp/hidpp20/IOnboardProfiles.h

Copyright 2015 Benjamin Tissoires <benjamin.tissoires@gmail.com>
Copyright 2015 Red Hat, Inc

Permission is hereby granted, free of charge, to any person obtaining a
copy of this software and associated documentation files (the "Software"),
to deal in the Software without restriction, including without limitation
the rights to use, copy, modify, merge, publish, distribute, sublicense,
and/or sell copies of the Software, and to permit persons to whom the
Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice (including the next
paragraph) shall be included in all copies or substantial portions of the
Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL
THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
DEALINGS IN THE SOFTWARE.

## Windows build runtime

The MinGW-w64 Release build links GCC and MinGW-w64 runtime components statically.
The runtime notices shipped under `licenses/` come from the
[MinGW-w64 14.0.0 runtime](https://github.com/mingw-w64/mingw-w64/tree/v14.0.0/COPYING.MinGW-w64-runtime),
[winpthreads 14.0.0](https://github.com/mingw-w64/mingw-w64/blob/v14.0.0/mingw-w64-libraries/winpthreads/COPYING),
and [GCC 16.2.0](https://github.com/gcc-mirror/gcc/tree/releases/gcc-16.2.0) source releases.

## Device photographs

The G502 X LIGHTSPEED black top and left-side product images are © Logitech.
The embedded bitmap resources are trimmed and resampled from the official
[top view](https://resource.logitechg.com/w_700,c_limit,f_png/content/dam/gaming/en/products/g502x-lightspeed/gallery/g502x-lightspeed-gallery-2-black.png)
and [left view](https://resource.logitechg.com/w_700,c_limit,f_png/content/dam/gaming/en/products/g502x-lightspeed/gallery/g502x-lightspeed-gallery-4-black.png).
The left view is rotated so the front of the mouse faces up.
