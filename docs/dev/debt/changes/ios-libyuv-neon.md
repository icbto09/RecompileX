# libwebrtc

## add Performance

- [libyuv without NEON on ARM64](../../../core/libs/CMakeLists.txt) (libwebrtc) - the bundled libyuv is built with `LIBYUV_DISABLE_NEON`, `LIBYUV_DISABLE_SVE` and `LIBYUV_DISABLE_SME` on ARM64 hosts, so frame scaling and conversion use libyuv's portable C rows. Building its `row_neon64.cc`, `scale_neon64.cc` and SVE sources with the `-march` flags libyuv's own build gives them would make these paths vectorized on iOS.
