# third-party notices

Pebble Isle is © 2026 Sunny Patel, all rights reserved (see [LICENSE](LICENSE)). The components
below are not owned by the author. They remain the property of their respective authors and are
used under the licenses reproduced or referenced here, which apply to those components only.
This file ships with every binary release, as their licenses require.

## linked into the game binary

### libogc

Copyright (C) 2004 - 2025 Michael Wiedenbauer (shagkur), Dave Murphy (WinterMute).
Wii Remote interface also by Hector Martin (marcan); kernel (Tuxedo) copyright fincs, devkitPro.
Source: https://github.com/devkitPro/libogc

```
This software is provided 'as-is', without any express or implied warranty. In no event will
the authors be held liable for any damages arising from the use of this software.

Permission is granted to anyone to use this software for any purpose, including commercial
applications, and to alter it and redistribute it freely, subject to the following restrictions:

1. The origin of this software must not be misrepresented; you must not claim that you wrote
   the original software. If you use this software in a product, an acknowledgment in the
   product documentation would be appreciated but is not required.
2. Altered source versions must be plainly marked as such, and must not be misrepresented as
   being the original software.
3. This notice may not be removed or altered from any source distribution.
```

The threading code derives from the RTEMS project (https://www.rtems.org):

```
COPYRIGHT (c) 1989-1999 On-Line Applications Research Corporation (OAR).
Copyright (C) 1999  Eric Valette (eric.valette@free.fr)

Redistribution and use in source and binary forms, with or without modification, are
permitted provided that the following conditions are met:
1. Redistributions of source code must retain the above copyright notice, this list of
   conditions and the following disclaimer.
2. Redistributions in binary form must reproduce the above copyright notice, this list of
   conditions and the following disclaimer in the documentation and/or other materials
   provided with the distribution.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY EXPRESS OR
IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND
FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT OWNER OR
CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR
OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
POSSIBILITY OF SUCH DAMAGE.
```

Two of its files, the video driver (video.c) and the SD slot driver (wiisd.c), carry a BSD
license of their own:

```
video.c:  Copyright (C) 2004 - 2008
          Michael Wiedenbauer (shagkur), Dave Murphy (WinterMute)
wiisd.c:  Copyright (c) 2008
          Michael Wiedenbauer (shagkur), Dave Murphy (WinterMute), Sven Peter <svpe@gmx.net>
```

Their terms are word for word those printed under libbte below.

### libwiiuse (wiiuse, as distributed with libogc)

Copyright 2006-2007 Michael Laforest. Licensed under the GNU General Public License version 3
with the following linking exception, under which Pebble Isle links it unmodified
(full license: https://github.com/devkitPro/libogc/blob/v3.2.1/wiiuse/license_libogc.txt):

```
As a special exception, the copyright holders of this library give you permission to link
this library with independent modules to produce an executable, regardless of the license
terms of these independent modules, and to copy and distribute the resulting executable under
terms of your choice, provided that you also meet, for each linked independent module, the
terms and conditions of the license of that module. An independent module is a module which
is not derived from or based on this library.
```

### libbte (lwBT Bluetooth stack, as distributed with libogc)

Copyright (c) 2003 EISLAB, Lulea University of Technology. All rights reserved.
Its headers include parts of the uIP TCP/IP stack: Copyright (c) 2001-2003, Adam Dunkels. All
rights reserved. Both are under these terms:

```
Redistribution and use in source and binary forms, with or without modification, are
permitted provided that the following conditions are met:
1. Redistributions of source code must retain the above copyright notice, this list of
   conditions and the following disclaimer.
2. Redistributions in binary form must reproduce the above copyright notice, this list of
   conditions and the following disclaimer in the documentation and/or other materials
   provided with the distribution.
3. The name of the author may not be used to endorse or promote products derived from this
   software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE AUTHOR ``AS IS'' AND ANY EXPRESS OR IMPLIED WARRANTIES,
INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A
PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY DIRECT,
INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED
TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```

### libasnd (ASND audio library, as distributed with libogc)

Copyright (c) 2008 Hermes (www.entuwii.net). All rights reserved.

```
Redistribution and use in source and binary forms, with or without modification, are
permitted provided that the following conditions are met:
- Redistributions of source code must retain the above copyright notice, this list of
  conditions and the following disclaimer.
- Redistributions in binary form must reproduce the above copyright notice, this list of
  conditions and the following disclaimer in the documentation and/or other materials
  provided with the distribution.
- The names of the contributors may not be used to endorse or promote products derived from
  this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY EXPRESS OR
IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND
FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT OWNER OR
CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR
OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
POSSIBILITY OF SUCH DAMAGE.
```

### libdvm (SD card and USB storage, distributed by devkitPro as libfat 2)

Copyright fincs, devkitPro. Source: https://github.com/devkitPro/libdvm

```
Zope Public License (ZPL) Version 2.1

A copyright notice accompanies this license document that identifies
the copyright holders.

This license has been certified as open source. It has also been
designated as GPL compatible by the Free Software Foundation (FSF).

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are
met:

 1. Redistributions in source code must retain the accompanying
    copyright notice, this list of conditions, and the following
    disclaimer.

 2. Redistributions in binary form must reproduce the accompanying
    copyright notice, this list of conditions, and the following
    disclaimer in the documentation and/or other materials provided
    with the distribution.

 3. Names of the copyright holders must not be used to endorse or
    promote products derived from this software without prior written
    permission from the copyright holders.

 4. The right to distribute this software or to use it for any purpose
    does not give you the right to use Servicemarks (sm) or Trademarks
    (tm) of the copyright holders. Use of them is covered by separate
    agreement with the copyright holders.

 5. If any files are modified, you must cause the modified files to
    carry prominent notices stating that you changed the files and the
    date of any change.

Disclaimer

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS ``AS IS'' AND ANY
EXPRESSED OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDERS BE
LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR
BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY,
WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE
OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN
IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```

### FatFs (inside libdvm, with devkitPro's changes)

Source: http://elm-chan.org/fsw/ff/ and https://github.com/devkitPro/fatfs-mod

```
FatFs - Generic FAT Filesystem module  R0.15a

Copyright (C) 2024, ChaN, all right reserved.

FatFs module is an open source software. Redistribution and use of FatFs in
source and binary forms, with or without modification, are permitted provided
that the following condition is met:

1. Redistributions of source code must retain the above copyright notice,
   this condition and the following disclaimer.

This software is provided by the copyright holder and contributors "AS IS"
and any warranties related to this software are DISCLAIMED.
The copyright owner or contributors be NOT LIABLE for any damages caused
by use of this software.
```

### newlib C library and gcc runtime (devkitPPC)

The C standard library (newlib 4.6.0.20260123, with devkitPro's changes) is a collection of
permissively licensed parts. The complete license text of that release is in
[assets/licenses/newlib.txt](assets/licenses/newlib.txt) and ships with every binary release as
`COPYING-newlib.txt`.

The gcc runtime support library (libgcc) is under the GNU General Public License version 3 with
the GCC Runtime Library Exception 3.1 (https://www.gnu.org/licenses/gcc-exception-3.1.html), which
lets a program compiled with gcc contain it under terms of the program's own choice.

## fonts (assets/fonts, embedded into the game binary)

**Barlow** and **Barlow Condensed**: Copyright 2017 The Barlow Project Authors
(https://github.com/jpt/barlow). Licensed under the SIL Open Font License, Version 1.1; the
full license is in [assets/fonts/OFL.txt](assets/fonts/OFL.txt) and ships with every binary release
as `OFL-Barlow.txt`. The font files are unmodified. The glyph atlases in src/gen are made from them
and stay under the same license. The fonts are not sold by themselves.

The cover art in docs/assets/boxart is also set in **Inter**: Copyright 2020 The Inter Project
Authors (https://github.com/rsms/inter), SIL Open Font License, Version 1.1. The font itself is
neither in this repository nor in the game.

## used to build and test, not distributed

devkitPro / devkitPPC toolchain, Docker, Dolphin Emulator (headless testing only, no Dolphin
code is included), Python, Pillow, NumPy, SciPy, FFmpeg and Remotion (cover art). These tools are
not part of the Pebble Isle distribution.
