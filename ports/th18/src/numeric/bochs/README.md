# TH18 x87 arithmetic

Source: [Bochs](https://github.com/bochs-emu/Bochs), commit `ce43ee8`.

Only the FSINCOS implementation and its SoftFloat dependencies are included.
`fpu/fsincos.cc` is a derivative retaining the FSINCOS path; standalone FSIN,
FCOS and FPTAN entry points are omitted. `config.h` supplies the types and
little-endian configuration for TH18's x86/wasm32 targets.

Original notices remain in each source. SoftFloat 3e uses the BSD terms in
`softfloat3e/COPYING.txt`; the Bochs headers and wide-integer helpers retain
their LGPL terms, with the license in `COPYING.LGPL`. The transcendental
extension's redistribution terms are at the head of `fpu/fsincos.cc`.
