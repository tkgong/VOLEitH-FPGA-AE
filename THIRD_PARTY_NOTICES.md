# Third-party material

The files of this artifact are released under the MIT License (`LICENSE`), except for the material listed here, which
keeps the licence of its origin.

## Vitis Security Library (Apache License 2.0)

`fpga/src/sha3.hpp` and `fpga/src/aes.hpp` come from the Vitis Security Library
(https://github.com/Xilinx/Vitis_Libraries, `security/L1/include/xf_security`, release 2023.2).

    Copyright (C) 2019-2022, Xilinx, Inc.
    Copyright (C) 2022-2023, Advanced Micro Devices, Inc.
    Licensed under the Apache License, Version 2.0

The text of that licence is in `LICENSES/Apache-2.0.txt`. Both files were modified for this work:

- `sha3.hpp`: storage and pipeline pragmas changed; `shake_extensible` added.
- `aes.hpp`: the S-box tables bound to block RAM (storage pragmas); formatting.

## merlin (MIT License)

The STROBE-128 and transcript code in `fpga/host/fs_transcript.{h,cpp}`, `fpga/host_legacy/fs_transcript.{h,cpp}` and
`fpga/src/merlin_hls.{h,cpp}` is a C++ port of `strobe.rs` and `transcript.rs` of the merlin crate, version 3.0.0
(https://github.com/zkcrypto/merlin).

    MIT License

    Copyright (c) 2018 Henry de Valence.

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

## swanky (MIT License)

`baseline/` is a copy of the swanky workspace (https://github.com/GaloisInc/swanky), Copyright (c) 2019-2026 Galois,
Inc., with the benchmark additions used by this artifact. Its licence is `baseline/LICENSE`.

## Not distributed

`experiments/optional/groth16` uses circom, circomlib and snarkjs (GPL-3.0). They are installed by the user and are
not part of this artifact.
