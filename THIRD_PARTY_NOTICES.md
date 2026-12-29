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
