# Third-party notices

ratsnest is licensed under the MIT License. Portions derive from or are
informed by the software below and remain subject to their original notices.
Paper and algorithm acknowledgements that do not involve copied software are
listed in `docs/attribution.md`.

## Mutable Instruments Rings, Clouds and stmlib — MIT

Rings and stmlib apply to `src/dsp/resonate.h`, `src/dsp/modules/modal.cpp`,
and `src/dsp/modules/string.cpp`; Clouds applies to
`src/dsp/modules/grains.cpp`.

### Rings and Clouds

Copyright 2015 Emilie Gillet (Rings).
Copyright 2014 Emilie Gillet (Clouds).

Author: Emilie Gillet (emilie.o.gillet@gmail.com)

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in
all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
THE SOFTWARE.

See http://creativecommons.org/licenses/MIT/ for more information.

### stmlib

Except when noted otherwise, all code is copyright Emilie Gillet and is
released under the MIT License with the following notice:

Copyright 2012 Emilie Gillet.

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in
all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
THE SOFTWARE.

## readerwriterqueue — BSD-2-Clause

The cached-index optimization in `src/rt/spsc.h` is informed by Cameron
Desrochers' readerwriterqueue.

This license applies to all the code in this repository except that written by
third parties, namely the files in benchmarks/ext, which have their own
licenses, and Jeff Preshing's semaphore implementation (used in the blocking
queues) which has a zlib license (embedded in atomicops.h).

Simplified BSD License:

Copyright (c) 2013-2021, Cameron Desrochers
All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:

* Redistributions of source code must retain the above copyright notice,
  this list of conditions and the following disclaimer.
* Redistributions in binary form must reproduce the above copyright notice,
  this list of conditions and the following disclaimer in the documentation
  and/or other materials provided with the distribution.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE
LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
POSSIBILITY OF SUCH DAMAGE.

## Music Synthesizer for Android — Apache-2.0

Applies to the behavioural constants and tables restated as data in
`tools/syx2patch.py` (envelope rate and level curves, keyboard-scaling,
velocity, pitch-envelope and LFO tables) and to the `curve: db` envelope
constants in `src/dsp/modules/fm.cpp`. No source code was copied; the
implementations were written locally. See `docs/attribution.md`.

Upstream: https://github.com/google/music-synthesizer-for-android

Copyright 2012 Google Inc.
Copyright 2013 Google Inc.

Licensed under the Apache License, Version 2.0 (the "License"); you may not
use these files except in compliance with the License. Unless required by
applicable law or agreed to in writing, software distributed under the
License is distributed on an "AS IS" BASIS, WITHOUT WARRANTIES OR CONDITIONS
OF ANY KIND, either express or implied. See the License for the specific
language governing permissions and limitations under the License. The full
license text follows.

```text

                                 Apache License
                           Version 2.0, January 2004
                        http://www.apache.org/licenses/

   TERMS AND CONDITIONS FOR USE, REPRODUCTION, AND DISTRIBUTION

   1. Definitions.

      "License" shall mean the terms and conditions for use, reproduction,
      and distribution as defined by Sections 1 through 9 of this document.

      "Licensor" shall mean the copyright owner or entity authorized by
      the copyright owner that is granting the License.

      "Legal Entity" shall mean the union of the acting entity and all
      other entities that control, are controlled by, or are under common
      control with that entity. For the purposes of this definition,
      "control" means (i) the power, direct or indirect, to cause the
      direction or management of such entity, whether by contract or
      otherwise, or (ii) ownership of fifty percent (50%) or more of the
      outstanding shares, or (iii) beneficial ownership of such entity.

      "You" (or "Your") shall mean an individual or Legal Entity
      exercising permissions granted by this License.

      "Source" form shall mean the preferred form for making modifications,
      including but not limited to software source code, documentation
      source, and configuration files.

      "Object" form shall mean any form resulting from mechanical
      transformation or translation of a Source form, including but
      not limited to compiled object code, generated documentation,
      and conversions to other media types.

      "Work" shall mean the work of authorship, whether in Source or
      Object form, made available under the License, as indicated by a
      copyright notice that is included in or attached to the work
      (an example is provided in the Appendix below).

      "Derivative Works" shall mean any work, whether in Source or Object
      form, that is based on (or derived from) the Work and for which the
      editorial revisions, annotations, elaborations, or other modifications
      represent, as a whole, an original work of authorship. For the purposes
      of this License, Derivative Works shall not include works that remain
      separable from, or merely link (or bind by name) to the interfaces of,
      the Work and Derivative Works thereof.

      "Contribution" shall mean any work of authorship, including
      the original version of the Work and any modifications or additions
      to that Work or Derivative Works thereof, that is intentionally
      submitted to Licensor for inclusion in the Work by the copyright owner
      or by an individual or Legal Entity authorized to submit on behalf of
      the copyright owner. For the purposes of this definition, "submitted"
      means any form of electronic, verbal, or written communication sent
      to the Licensor or its representatives, including but not limited to
      communication on electronic mailing lists, source code control systems,
      and issue tracking systems that are managed by, or on behalf of, the
      Licensor for the purpose of discussing and improving the Work, but
      excluding communication that is conspicuously marked or otherwise
      designated in writing by the copyright owner as "Not a Contribution."

      "Contributor" shall mean Licensor and any individual or Legal Entity
      on behalf of whom a Contribution has been received by Licensor and
      subsequently incorporated within the Work.

   2. Grant of Copyright License. Subject to the terms and conditions of
      this License, each Contributor hereby grants to You a perpetual,
      worldwide, non-exclusive, no-charge, royalty-free, irrevocable
      copyright license to reproduce, prepare Derivative Works of,
      publicly display, publicly perform, sublicense, and distribute the
      Work and such Derivative Works in Source or Object form.

   3. Grant of Patent License. Subject to the terms and conditions of
      this License, each Contributor hereby grants to You a perpetual,
      worldwide, non-exclusive, no-charge, royalty-free, irrevocable
      (except as stated in this section) patent license to make, have made,
      use, offer to sell, sell, import, and otherwise transfer the Work,
      where such license applies only to those patent claims licensable
      by such Contributor that are necessarily infringed by their
      Contribution(s) alone or by combination of their Contribution(s)
      with the Work to which such Contribution(s) was submitted. If You
      institute patent litigation against any entity (including a
      cross-claim or counterclaim in a lawsuit) alleging that the Work
      or a Contribution incorporated within the Work constitutes direct
      or contributory patent infringement, then any patent licenses
      granted to You under this License for that Work shall terminate
      as of the date such litigation is filed.

   4. Redistribution. You may reproduce and distribute copies of the
      Work or Derivative Works thereof in any medium, with or without
      modifications, and in Source or Object form, provided that You
      meet the following conditions:

      (a) You must give any other recipients of the Work or
          Derivative Works a copy of this License; and

      (b) You must cause any modified files to carry prominent notices
          stating that You changed the files; and

      (c) You must retain, in the Source form of any Derivative Works
          that You distribute, all copyright, patent, trademark, and
          attribution notices from the Source form of the Work,
          excluding those notices that do not pertain to any part of
          the Derivative Works; and

      (d) If the Work includes a "NOTICE" text file as part of its
          distribution, then any Derivative Works that You distribute must
          include a readable copy of the attribution notices contained
          within such NOTICE file, excluding those notices that do not
          pertain to any part of the Derivative Works, in at least one
          of the following places: within a NOTICE text file distributed
          as part of the Derivative Works; within the Source form or
          documentation, if provided along with the Derivative Works; or,
          within a display generated by the Derivative Works, if and
          wherever such third-party notices normally appear. The contents
          of the NOTICE file are for informational purposes only and
          do not modify the License. You may add Your own attribution
          notices within Derivative Works that You distribute, alongside
          or as an addendum to the NOTICE text from the Work, provided
          that such additional attribution notices cannot be construed
          as modifying the License.

      You may add Your own copyright statement to Your modifications and
      may provide additional or different license terms and conditions
      for use, reproduction, or distribution of Your modifications, or
      for any such Derivative Works as a whole, provided Your use,
      reproduction, and distribution of the Work otherwise complies with
      the conditions stated in this License.

   5. Submission of Contributions. Unless You explicitly state otherwise,
      any Contribution intentionally submitted for inclusion in the Work
      by You to the Licensor shall be under the terms and conditions of
      this License, without any additional terms or conditions.
      Notwithstanding the above, nothing herein shall supersede or modify
      the terms of any separate license agreement you may have executed
      with Licensor regarding such Contributions.

   6. Trademarks. This License does not grant permission to use the trade
      names, trademarks, service marks, or product names of the Licensor,
      except as required for reasonable and customary use in describing the
      origin of the Work and reproducing the content of the NOTICE file.

   7. Disclaimer of Warranty. Unless required by applicable law or
      agreed to in writing, Licensor provides the Work (and each
      Contributor provides its Contributions) on an "AS IS" BASIS,
      WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or
      implied, including, without limitation, any warranties or conditions
      of TITLE, NON-INFRINGEMENT, MERCHANTABILITY, or FITNESS FOR A
      PARTICULAR PURPOSE. You are solely responsible for determining the
      appropriateness of using or redistributing the Work and assume any
      risks associated with Your exercise of permissions under this License.

   8. Limitation of Liability. In no event and under no legal theory,
      whether in tort (including negligence), contract, or otherwise,
      unless required by applicable law (such as deliberate and grossly
      negligent acts) or agreed to in writing, shall any Contributor be
      liable to You for damages, including any direct, indirect, special,
      incidental, or consequential damages of any character arising as a
      result of this License or out of the use or inability to use the
      Work (including but not limited to damages for loss of goodwill,
      work stoppage, computer failure or malfunction, or any and all
      other commercial damages or losses), even if such Contributor
      has been advised of the possibility of such damages.

   9. Accepting Warranty or Additional Liability. While redistributing
      the Work or Derivative Works thereof, You may choose to offer,
      and charge a fee for, acceptance of support, warranty, indemnity,
      or other liability obligations and/or rights consistent with this
      License. However, in accepting such obligations, You may act only
      on Your own behalf and on Your sole responsibility, not on behalf
      of any other Contributor, and only if You agree to indemnify,
      defend, and hold each Contributor harmless for any liability
      incurred by, or claims asserted against, such Contributor by reason
      of your accepting any such warranty or additional liability.

   END OF TERMS AND CONDITIONS

   APPENDIX: How to apply the Apache License to your work.

      To apply the Apache License to your work, attach the following
      boilerplate notice, with the fields enclosed by brackets "[]"
      replaced with your own identifying information. (Don't include
      the brackets!)  The text should be enclosed in the appropriate
      comment syntax for the file format. We also recommend that a
      file or class name and description of purpose be included on the
      same "printed page" as the copyright notice for easier
      identification within third-party archives.

   Copyright [yyyy] [name of copyright owner]

   Licensed under the Apache License, Version 2.0 (the "License");
   you may not use this file except in compliance with the License.
   You may obtain a copy of the License at

       http://www.apache.org/licenses/LICENSE-2.0

   Unless required by applicable law or agreed to in writing, software
   distributed under the License is distributed on an "AS IS" BASIS,
   WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
   See the License for the specific language governing permissions and
   limitations under the License.
```

## hiir — WTFPL v2

Applies to `tools/design_halfband.py` (the half-band coefficient formula)
and the coefficients it generated in `src/dsp/oversample.h`.

hiir, by Laurent de Soras, 2005-2020, is distributed under the Do What The
Fuck You Want To Public License, Version 2:

            DO WHAT THE FUCK YOU WANT TO PUBLIC LICENSE
                    Version 2, December 2004

 Copyright (C) 2004 Sam Hocevar <sam@hocevar.net>

 Everyone is permitted to copy and distribute verbatim or modified
 copies of this license document, and changing it is allowed as long
 as the name is changed.

            DO WHAT THE FUCK YOU WANT TO PUBLIC LICENSE
   TERMS AND CONDITIONS FOR COPYING, DISTRIBUTION AND MODIFICATION

  0. You just DO WHAT THE FUCK YOU WANT TO.

## PipeWire — MIT

PipeWire is an external runtime/link dependency and is not vendored.

Copyright © 2018 Wim Taymans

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
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
DEALINGS IN THE SOFTWARE.

---

The above is the version of the MIT "Expat" License used by X.org:

    http://cgit.freedesktop.org/xorg/xserver/tree/COPYING

## doctest — MIT

doctest v2.4.12 is fetched at test-build time and is not vendored.

The MIT License (MIT)

Copyright (c) 2016-2023 Viktor Kirilov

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

## CLAP — MIT

Applies to `ratsnest`, `ratsnest.clap` and the `plugin` module, built against
the CLAP 1.2.9 headers (fetched at build time, not vendored).

MIT License

Copyright (c) 2021 Alexandre BIQUE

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

## Emscripten and musl — MIT

Applies only to the browser compiler (`web/`), whose published JavaScript and
WebAssembly include Emscripten 4.0.23's runtime and parts of the musl C
library. They also include parts of LLVM's libc++ and compiler-rt, under the
Apache License 2.0 with LLVM Exceptions
(<https://llvm.org/LICENSE.txt>). None of these is vendored.

Copyright (c) 2010-2014 Emscripten authors
(<https://github.com/emscripten-core/emscripten/blob/4.0.23/AUTHORS>).
Copyright © 2005-2020 Rich Felker, et al. (musl)

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in
all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
THE SOFTWARE.

## MIT KEMAR HRTF measurements — free use, citation requested

`src/dsp/hrtf_table.inc` is computed from these measurements by
`tools/hrtf.py` (what was changed: `docs/attribution.md`).

> This HRTF data is Copyright 1994 by the MIT Media Lab. It is provided
> without any usage restrictions.

The authors ask to be cited when the data is used for research or commercial
applications: Bill Gardner and Keith Martin, "HRTF Measurements of a KEMAR
Dummy-Head Microphone", MIT Media Lab Perceptual Computing Technical Report
#280, May 1994. Terms: https://sound.media.mit.edu/resources/KEMAR/hrtfdoc.txt

## University of Iowa Musical Instrument Samples — free use

Applies to `src/dsp/guitar_nylon.inc` and `src/dsp/cello.inc`, network weights
fitted to these recordings. No audio from the set is included. The collection's page
(<https://theremin.music.uiowa.edu/MIS.html>) states:

> The University of Iowa Musical Instrument Samples (MIS) are created by
> Lawrence Fritts, Director of the Electronic Music Studios and Professor of
> Composition at the University of Iowa. Since 1997, these recordings have been
> freely available on this website and may be downloaded and used for any
> projects, without restrictions.

## Bridge force of a bowed cello string — CC BY 4.0

Applies to the `pressure` law in `src/dsp/modules/cello.cpp`, two numbers fitted
to this dataset; no data from it is included. By Alessio Lampis, University of
Music and Performing Arts Vienna (<https://zenodo.org/records/10619541>), under
Creative Commons Attribution 4.0 International
(<https://creativecommons.org/licenses/by/4.0/>).

## Meta Open Sound, Meta Steel Guitar — CC0 1.0

Applies to `src/dsp/guitar_steel.inc`, network weights fitted to these
recordings. No audio from the set is included. The set is dedicated to the
public domain under Creative Commons CC0 1.0 Universal
(<https://github.com/facebookincubator/Meta-open-sound>,
<https://creativecommons.org/publicdomain/zero/1.0/>).

## Meta Open Sound, Meta Electric Bass — CC0 1.0

Applies to `src/dsp/bass.inc`, network weights fitted to these recordings. No
audio from the set is included. The set is dedicated to the public domain under
Creative Commons CC0 1.0 Universal
(<https://github.com/facebookincubator/Meta-open-sound>,
<https://creativecommons.org/publicdomain/zero/1.0/>).

## Growlybass, Black And Blue Basses, Pastabass — CC0 1.0

Applies to the rules for velocity and damping in `src/dsp/modules/bass.cpp`,
fitted to these recordings published by Karoryfer Samples. No audio from the
sets is included. Public domain under Creative Commons CC0 1.0 Universal
(<https://github.com/sfzinstruments/karoryfer.growlybass>,
<https://github.com/sfzinstruments/karoryfer.black-and-blue-basses>,
<https://github.com/sfzinstruments/karoryfer.pastabass>).

## Black And Green Guitars — CC0 1.0

Applies to `src/dsp/guitar_electric.inc`, network weights fitted to these
recordings by Brian Wood, published by Karoryfer Lecolds. No audio from the set
is included. Public domain under Creative Commons CC0 1.0 Universal
(<https://github.com/sfzinstruments/karoryfer.black-and-green-guitars>).

## Guitar-TECHS — CC BY 4.0

Applies to `src/dsp/guitar_electric.inc`, network weights fitted in part to this
dataset's direct-input single notes and palm mutes (player 1). No audio from it
is included; `docs/attribution.md` says what was done with it. By Hegel Emmanuel
Pedroza Villalobos, Termeh Taheri, Wallace Abreu, Ryan Corey and Iran R. Roman
(<https://zenodo.org/records/14963133>), under Creative Commons Attribution 4.0
International (<https://creativecommons.org/licenses/by/4.0/>).

## MuldjordKit — CC BY 4.0

Applies to `src/dsp/drum_snare.inc`: network weights fitted to these
recordings, and the first 21 ms of a few strokes, mixed from several microphones
and altered as `docs/attribution.md` says. By Lars Muldjord, mapped to SFZ by kinwie
(<https://github.com/sfzinstruments/DrumGizmo.MuldjordKit>), under Creative
Commons Attribution 4.0 International
(<https://creativecommons.org/licenses/by/4.0/>).

## DRSKit — CC BY 4.0

Applies to `src/dsp/drum_kick.inc`, `src/dsp/drum_tom.inc` and
`src/dsp/drum_floor.inc`: network weights fitted to these recordings, and the
first 21 ms of a few strokes, mixed from several microphones and altered as
`docs/attribution.md` says. By the DrumGizmo team and Jes Eiler of DRSDrums,
mapped to SFZ by kinwie
(<https://github.com/sfzinstruments/DrumGizmo.DRSKit>), under Creative Commons
Attribution 4.0 International (<https://creativecommons.org/licenses/by/4.0/>).

## Big Rusty Drums — CC0 1.0

Applies to `src/dsp/drum_hat.inc`, `src/dsp/drum_ride.inc` and
`src/dsp/drum_crash.inc`: network weights fitted to these recordings by
Karoryfer Samples, and the first 11 ms of a few strokes. Public domain under
Creative Commons CC0 1.0 Universal
(<https://github.com/sfzinstruments/karoryfer.big-rusty-drums>).
