# dsce_pixel_frontend Submodule Expected Specifications

> This document records the specification that `dsce_pixel_frontend` expects from each submodule it instantiates or directly depends on. It does not describe `dsce_pixel_frontend` itself. Each entry uses the same section structure as a `_spec.md` document.

(no submodules)

`dsce_pixel_frontend` instantiates no hardware submodule. Its only direct design dependencies are the compile-time type `dsce_types_pkg::cfg_t` and the combinational function `dsce_math_pkg::imin`; these are package context, not hardware units with ports or instances, so no submodule entry applies.
