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
Onboard button slot orders across the listed Logitech G models were cross-checked
against hardware layout facts documented in `libratbag/piper` (`data/svgs`),
`AprilNEA/OpenLogi` (`crates/openlogi-core/src/binding/gaming.rs`), and
`hex-dump/perihub` (`docs/protocols/logitech-onboard-profiles.md` and captured device
fixtures); only slot-order facts are used, with no third-party GPL code or SVG
artwork incorporated.

The relevant upstream files carry the following permissive notice. This project
does not include the libratbag runtime or its macro implementation.

Device-information fields were also checked against Logitech's public HID++
0x0003 v1 specification (notably the active-link PID in firmware reply bytes
9–10): https://lekensteyn.nl/files/logitech/x0003_deviceinfo.html .
The sensor index, discrete DPI list and step encoding follow the
[HID++ 0x2201 v1 Adjustable DPI specification](https://lekensteyn.nl/files/logitech/x2201_adjustabledpi.html).
Local device snapshots and backups are excluded from the source and portable distributions.

The G502, G PRO Wireless, G604 and G903 HERO cases in `tests/tests.cpp` reproduce selected public
sector fields in synthetic snapshots. Device identifiers specific to a unit,
firmware captures and user profile names are omitted. Field sources include

- G502 HERO action parameters on [255-byte pages](https://github.com/Ahmedxsaad/g502-hub/blob/main/tests/fixtures/onboard-c08b.json) and [256-byte pages](https://github.com/hex-dump/perihub/tree/f77931380e0258b00cc76de1905abaa2788c433e/crates/perihub-core/tests/fixtures/g502).
- G502 Proteus Core slot 5 and bytes 209–229 in [amfern's before/after capture](https://gist.github.com/amfern/aac977f1da47916b60e742f15e96952e).
- G PRO Wireless swapped buttons and erased profile slots in [libratbag issue 1875](https://github.com/libratbag/libratbag/issues/1875).
- G604 macro references and native action parameters in [PeriHub's sector fixtures](https://github.com/hex-dump/perihub/tree/f77931380e0258b00cc76de1905abaa2788c433e/crates/perihub-core/tests/fixtures/g604).
- Directory flags and reserved bytes in the [G502 X wired capture](https://github.com/elberacasa/omalogi/blob/d722f076253bf2541d0d191c24ead3df78acd233/tests/fixtures/g502x-c099.json) and the [G903 HERO owner's report](https://github.com/hex-dump/perihub/issues/115).

`tests/openmouse_captures.hpp` contains public device data from OpenMouse's
[pinned regression fixtures](https://github.com/OpenMouse-Project/mouse-protocol/blob/088b7dd644663602c53ca92027bb995fb3e65d79/src/drivers/logitech/onboard-profiles.test.ts).
The G102 LIGHTSYNC capture includes both complete sectors and their stored CRCs.
The first-generation PRO X SUPERLIGHT capture includes the complete active profile.
Its owner published the five directory entries and terminator. The offline test
supplies the directory tail, its CRC and the disabled pages to form a complete test snapshot.
The mouse ran firmware `MPM25.01_B0018` and was paired to a `046d:c547` receiver.
[SUPERLIGHT capture and DPI writeback](https://github.com/OpenMouse-Project/mouse-protocol/issues/159) ·
[Format 4 fixture](https://github.com/OpenMouse-Project/mouse-protocol/pull/175) ·
[Earlier lift-off write error](https://github.com/OpenMouse-Project/mouse-protocol/pull/46)

The G102 LIGHTSYNC variant `046d:c09d` follows the unlisted wired-device path.
Its public log shows a format 4 descriptor and 255-byte sectors, plus a failed
button/macro update. Successful binding readback and physical button checks for
this PID are still needed to document its button behavior. [libratbag issue 1500](https://github.com/libratbag/libratbag/issues/1500)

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

## Device images

The embedded G502 X LIGHTSPEED top and left-side images were created by Ricky Tian
and are covered by the project's MIT license. The mouse illustrations, including
the G304/G305 top and left views, are original artwork under the same license.
Their SVG sources are in `src/assets/svg/` and their embedded BMP exports are in
`src/assets/`.
