# Third-party notices

slimvine's own source is licensed under the GNU GPL version 3 or later
(`LICENSE`).

The provider shared objects do not vendor third-party source code. They load
the TV's own DRM libraries at runtime (`libwidevine-wrapper.so`,
`libwvcdm_shared.so`, `libplayreadycdmadapter.so`); those platform libraries
are not redistributed with slimvine.

The armel binaries link the GCC runtime (libstdc++, libgcc) statically using
the GCC Runtime Library Exception, which permits distribution without
additional licensing conditions. The DRM interface declarations in
`native/common/cdm_abi.h` and the implementation in `native/common/` are
slimvine's own clean-room implementation of the documented interface
contract in `docs/cdm-abi.md`.

Host tests vendor Catch2 v2.13.10 (`native/tests/third_party/catch2/catch.hpp`)
under the Boost Software License 1.0; the licence text is in
`native/tests/third_party/catch2/LICENSE.txt`. Catch2 is used only by the
host test binaries and is not linked into the TV plugins.
