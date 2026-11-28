# TH18 x87 arithmetic

Source: [Bochs](https://github.com/bochs-emu/Bochs), commit `ce43ee8`.

Only FSIN/FCOS/FSINCOS and scalar extended arithmetic used by TH18 are included.
`fpu/fsincos.cc` retains the separate FSIN/FCOS and FSINCOS paths; FPTAN is
omitted. `config.h` supplies the types and little-endian configuration for
TH18's x86/wasm32 targets.

The wasm32 build enables Bochs' Clang integer and leading-zero intrinsics.
In argument reduction the initial zero quotient bits are skipped before
continuing the original integer remainder loop.

Original notices remain in each source. SoftFloat 3e uses the BSD terms in
`softfloat3e/COPYING.txt`; the Bochs headers and wide-integer helpers retain
their LGPL terms, with the license in `COPYING.LGPL`. The transcendental
extension's redistribution terms are at the head of `fpu/fsincos.cc`.
