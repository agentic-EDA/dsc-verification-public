# dsce_pixel_frontend Specification Document

> This document describes the specification of the `dsce_pixel_frontend` chip verification target. Keep the technical language precise, well-organized, and easy to reuse for verification. If an item does not exist, explicitly write "None" or "TBD"; do not delete the section.

## Introduction
- **Design Background**: `dsce_pixel_frontend` is the only elaborated hardware module in this design. It sits at the boundary between an upstream pixel producer and a downstream pixel consumer: it accepts a packed four-lane 16-bit pixel word plus a packed DSC configuration struct, and produces a packed four-lane 32-bit sample word. Configuration and pixels are the only inputs; the module has no child modules. Its type dependency is `dsce_types_pkg::cfg_t`, and it uses the combinational helper `imin` from `dsce_math_pkg`.
- **Design Goals**: Provide a purely combinational pixel-lane mapping that (a) zero-extends each 16-bit input pixel into its 32-bit output lane by default, and (b) when runtime configuration requests color conversion, replaces lanes 0, 1, and 2 with an integer RGB-to-YCoCg-style luma/chroma transform whose chroma scaling depends on the configured bits per component, while lane 3 always remains a zero-extended passthrough.

## Terms and Abbreviations in RTL Code

| Abbreviation | Full Term | Description |
| ---- | ---- | ---- |
| bpc | bits per component | `cfg.bits_per_component`, the runtime component-depth configuration that selects the chroma bias and the special 16-bpc chroma path. |
| RGB | Red-Green-Blue | The three color components carried in pixel lanes 0, 1, and 2. |
| YCoCg | Luma and chroma color transform | The integer luma/chroma-style transform applied to lanes 0, 1, and 2 when `cfg.convert_rgb` is nonzero. |
| co | Chroma orange difference | The signed 32-bit difference between pixel lane 0 and pixel lane 2. |
| cg | Chroma green difference | The signed 32-bit difference between pixel lane 1 and the luma-style midpoint value. |
| LSB | Least significant bit | Bit position 0 of a packed word. |
| MSB | Most significant bit | Highest bit position of a packed word. |
| Packed lane | Packed array element | One element of the ascending packed dimension `[0:3]`; lane 0 is the most significant lane of the packed port. |
| Two's complement | Two's-complement representation | The 32-bit encoding used when a signed transform result is assigned to an unsigned sample lane. |

## RTL Source Files

The extracted source directory contains a single Verilog/SystemVerilog module file with no includes, macros, or generate constructs.

File list:
- `fm_agent/extracted_functions/rtl/dsce_pixel_frontend-sv/dsce_pixel_frontend.sv`: declares the combinational `dsce_pixel_frontend` module with the `cfg`, `pixels`, and `samples` ports and the single always-combinational behavior.

## Top-Level Interface Overview
- **Module Name**: `dsce_pixel_frontend`
- **Port List**:

  | Signal Name | Direction | Width/Type | Reset Value | Description |
  | ------ | ---- | -------- | ------ | ---- |
  | cfg | input | `dsce_types_pkg::cfg_t` packed struct, 3392 bits | N/A | Runtime configuration. Only `cfg.convert_rgb` and `cfg.bits_per_component` are read by this module; the remaining members establish the packed width and field positions. |
  | pixels | input | `logic [0:3][15:0]` packed, 64 bits | N/A | Four unsigned 16-bit input pixel lanes in ascending lane order; lane 0 is the primary component, lanes 1 and 2 are color components, lane 3 is the passthrough/alpha component. |
  | samples | output | `logic [0:3][31:0]` packed, 128 bits | N/A | Four unsigned 32-bit output sample lanes in the same ascending lane order. |

- **Clock and Reset Requirements**: None. The module has no clock port, no reset port, no clocked process, no latch, and no initialized state. All outputs are pure combinational functions of the current `cfg` and `pixels` values. There is no clock domain, no reset polarity, no reset value, and no cycle-level latency relationship; any change on an input may propagate to the outputs after combinational delay only.
- **External Dependencies**: Compilation requires `dsce_types_pkg` (for `cfg_t`) and `dsce_math_pkg` (for `imin`) to be available. The module assumes the upstream driver presents a stable `cfg_t` and a stable four-lane pixel word whenever the outputs are sampled, and that `cfg.bits_per_component` is at least 1 so that the bias shift amount is non-negative. No valid/ready, request/response, streaming, memory, interrupt, or bus handshake exists; no backpressure, flush, replay, timeout, or response-matching obligation is defined.

## Functional Description

### Default Lane Passthrough

<FG-PASSTHROUGH>

- **Overview**: Covers the always-applied default mapping from each 16-bit input pixel lane to the corresponding 32-bit output sample lane, and the lane-alignment guarantee that holds in every configuration.
- **Execution Flow**: On every evaluation, for each lane index 0 through 3, the module assigns the zero-extended value of `pixels[c]` to `samples[c]`. The upper 16 bits of every default sample are zero. This mapping is established before any conditional transform is considered (`fm_agent/extracted_functions/rtl/dsce_pixel_frontend-sv/dsce_pixel_frontend.sv:16-18`).
- **Boundaries and Exceptions**: The default mapping is replaced for lanes 0, 1, and 2 only when `cfg.convert_rgb` is nonzero. Lane 3 is never replaced by any configuration. Because `pixels` is unsigned 16-bit, the zero-extended default value lies in 0 to 65535 inclusive.
- **Performance and Constraints**: The mapping is combinational and lane-parallel; all four lanes are produced in the same evaluation with no ordering or serialization.

#### Zero-Extended Lane Mapping

<FC-ZERO-EXTEND>

Each output lane `c` in the default path equals `{16'd0, pixels[c]}`, so the numeric value of `samples[c]` equals the unsigned value of `pixels[c]` and bits 31:16 are zero.

**Check points:**
- <CK-MAX-PIXEL> Drive all four pixel lanes with 16'hFFFF and `cfg.convert_rgb = 0`; expect every sample lane to be 32'h0000FFFF with bits 31:16 equal to zero.
- <CK-MIN-PIXEL> Drive all four pixel lanes with 16'h0000 and `cfg.convert_rgb = 0`; expect every sample lane to be 32'h00000000.
- <CK-MIXED-PIXEL> Drive pixels 16'h0001, 16'h00FF, 16'h8000, 16'hABCD with `cfg.convert_rgb = 0`; expect samples 32'h00000001, 32'h000000FF, 32'h00008000, 32'h0000ABCD respectively.

#### Lane Alignment

<FC-LANE-ALIGNMENT>

Output lane index `c` is derived from input pixel lane index `c` in the default path, and transformed lanes 1 and 2 are derived from pixel lanes 0, 1, and 2; no lane rotation, packing, or serialization occurs.

**Check points:**
- <CK-ONE-HOT-LANE> Set exactly one pixel lane to a distinctive nonzero value and the others to zero with `cfg.convert_rgb = 0`; expect only the same-index sample lane to carry that value.
- <CK-LANE-ORDER> Apply an ascending ramp across pixel lanes 0 through 3 with `cfg.convert_rgb = 0`; expect the same ascending order on sample lanes 0 through 3, confirming no reordering.

#### Lane 3 Passthrough Preservation

<FC-LANE3-PASSTHROUGH>

Lane 3 is never transformed: for every value of `cfg.convert_rgb` and `cfg.bits_per_component`, `samples[3]` equals `{16'd0, pixels[3]}`.

**Check points:**
- <CK-LANE3-CONVERT-ON> With `cfg.convert_rgb` nonzero and a distinctive `pixels[3]`, expect `samples[3]` to equal the zero-extended `pixels[3]` while lanes 0 through 2 carry transform results.
- <CK-LANE3-BPC-SWEEP> Sweep `cfg.bits_per_component` across supported values with `cfg.convert_rgb` nonzero and a fixed `pixels[3]`; expect `samples[3]` to remain the zero-extended pixel value for every depth.

### RGB Transform

<FG-RGB-TRANSFORM>

- **Overview**: Covers the luma-style and chroma-difference computations applied to pixel lanes 0, 1, and 2 when `cfg.convert_rgb` is nonzero, using signed 32-bit intermediate arithmetic.
- **Execution Flow**: With `P0`, `P1`, and `P2` denoting the unsigned 16-bit pixel lanes zero-extended to signed 32-bit values, the module computes `co = P0 - P2`, then a midpoint `temporary_value = P2 + (co >>> 1)`, then `cg = P1 - temporary_value`, and finally `samples[0] = temporary_value + (cg >>> 1)`. The chroma lanes are computed from `co` and `cg` with a configuration-dependent bias, as described in the chroma scaling group (`fm_agent/extracted_functions/rtl/dsce_pixel_frontend-sv/dsce_pixel_frontend.sv:20-23`).
- **Boundaries and Exceptions**: Because `temporary_value` equals the floor of `(P0 + P2) / 2` and `samples[0]` equals the floor of `(P1 + temporary_value) / 2`, for legal 16-bit unsigned pixel inputs lane 0 remains within 0 to 65535 and requires no saturation. The arithmetic right shift rounds toward negative infinity, so negative differences are not truncated toward zero.
- **Performance and Constraints**: The transform is combinational and evaluates in the same cycle as the input change. All intermediate values are signed 32-bit; no multi-cycle latency, buffering, or state is established.

#### Chroma Difference co

<FC-CO-DIFFERENCE>

When `cfg.convert_rgb` is nonzero, `co` is the signed 32-bit difference `P0 - P2`, with `P0` and `P2` zero-extended from unsigned pixel lanes 0 and 2.

**Check points:**
- <CK-CO-POSITIVE> With `pixels[0]` greater than `pixels[2]`, expect the lane 1 result to reflect a positive `co` difference in accordance with the selected chroma scaling path.
- <CK-CO-NEGATIVE> With `pixels[0]` less than `pixels[2]`, expect the lane 1 result to reflect a negative `co` difference, including arithmetic-right-shift rounding toward negative infinity where applicable.
- <CK-CO-ZERO> With `pixels[0]` equal to `pixels[2]`, expect `co` to be zero and lane 1 to equal the selected chroma bias term.

#### Midpoint and cg Difference

<FC-CG-DIFFERENCE>

When `cfg.convert_rgb` is nonzero, the midpoint is `P2 + (co >>> 1)` and `cg` is `P1 - midpoint`; these are signed 32-bit values.

**Check points:**
- <CK-MIDPOINT-EVEN> Choose `P0` and `P2` whose sum is even; expect the midpoint to equal their exact average and `cg` to equal `P1` minus that average.
- <CK-MIDPOINT-ODD> Choose `P0` and `P2` whose sum is odd; expect the midpoint to equal the floor of their average and `cg` to reflect that floored midpoint.
- <CK-CG-NEGATIVE> Choose `P1` smaller than the midpoint; expect a negative `cg` that propagates into lane 2 with the selected chroma bias.

#### Luma-Style Lane 0

<FC-LUMA>

When `cfg.convert_rgb` is nonzero, `samples[0] = midpoint + (cg >>> 1)`, which equals the floor of `(P1 + midpoint) / 2` for the signed 32-bit values involved.

**Check points:**
- <CK-LUMA-AVERAGE> With `P1 = 200`, `P0 = 100`, and `P2 = 50`, expect midpoint 75, `cg` 125, and `samples[0] = 137` (75 plus 62).
- <CK-LUMA-ROUND-DOWN> Choose values where `cg` is an odd positive number; expect the `cg >>> 1` term to be the floor of half the difference, not a rounded-up value.
- <CK-LUMA-EXTREMES> Drive `P0 = P1 = P2 = 0` and separately `P0 = P1 = P2 = 65535` with conversion enabled; expect `samples[0]` to be 0 and 65535 respectively, with no saturation artefact.

### Chroma Scaling by Component Depth

<FG-CHROMA-SCALING>

- **Overview**: Covers the generation of the two chroma-lane outputs from the signed differences `co` and `cg`, including the 16-bpc rounding/saturation path and the non-16-bpc biased-difference path.
- **Execution Flow**: The module derives `half = 1 << (cfg.bits_per_component - 1)` and uses `cfg.bits_per_component == 16` to select between two expressions. At 16 bpc, `samples[1] = imin(65535, ((co + 1) >>> 1) + half)` and `samples[2] = imin(65535, ((cg + 1) >>> 1) + half)`. At any other supported depth, `samples[1] = co + 2 * half` and `samples[2] = cg + 2 * half`, where `2 * half` equals `1 << cfg.bits_per_component` (`fm_agent/extracted_functions/rtl/dsce_pixel_frontend-sv/dsce_pixel_frontend.sv:15,25-30`).
- **Boundaries and Exceptions**: The 16-bpc path applies only an upper limit of 65535; it has no explicit lower clamp, although the arithmetic for legal 16-bit input pixels naturally produces chroma values of at least 1. The non-16-bpc path applies no saturation or masking: for legal pixel magnitudes within the configured component depth its result lies in 1 to `2^(bits_per_component+1) - 1` and fits in 16 bits, while pixel magnitudes wider than the configured depth may produce values outside 0 to 65535, which are carried as the 32-bit two's-complement pattern in the output lane. A `cfg.bits_per_component` value below 1 makes the bias shift amount negative and is outside the specified contract.
- **Performance and Constraints**: Both chroma lanes are computed combinationally in parallel from `co`, `cg`, and `cfg.bits_per_component`; there is no sequential storage, iteration, or cycle latency.

#### 16-bpc Rounded and Saturated Chroma

<FC-BPC16-CHROMA>

When `cfg.convert_rgb` is nonzero and `cfg.bits_per_component == 16`, lane 1 is `imin(65535, ((co + 1) >>> 1) + 32768)` and lane 2 is `imin(65535, ((cg + 1) >>> 1) + 32768)`.

**Check points:**
- <CK-BPC16-UPPER-SAT> With `P0 = 65535` and `P2 = 0`, expect lane 1 to be limited to 65535 even though the unbiased rounded half-difference plus 32768 would reach 65536.
- <CK-BPC16-LOWER-BOUND> With `P0 = 0` and `P2 = 65535`, expect lane 1 to be 1, the natural lower result for 16-bit inputs, with no explicit lower clamp applied.
- <CK-BPC16-ROUNDING> Choose `co = -1`; expect `((co + 1) >>> 1)` to be zero, so lane 1 equals 32768, distinguishing the rounded form from a truncating half-difference.

#### Non-16-bpc Biased Chroma

<FC-BPC-NON16-CHROMA>

When `cfg.convert_rgb` is nonzero and `cfg.bits_per_component` is not 16, lane 1 is `co + (1 << cfg.bits_per_component)` and lane 2 is `cg + (1 << cfg.bits_per_component)`, computed in signed 32-bit arithmetic with no saturation.

**Check points:**
- <CK-BPC8-NOMINAL> With `cfg.bits_per_component = 8`, `co = 50`, and `cg = 125`, expect lane 1 to be 306 and lane 2 to be 381 (bias 256 added to each difference).
- <CK-BPC8-NEGATIVE> With `cfg.bits_per_component = 8`, `co = -10`, and `cg = -5`, expect lane 1 to be 246 and lane 2 to be 251.
- <CK-BPC-NON16-NO-SAT> With `cfg.bits_per_component = 8` and 16-bit pixel inputs that produce a difference above 65535 minus the bias, expect lane 1 to carry the unsaturated signed result as a 32-bit two's-complement value rather than the 16-bit maximum.

#### Bias Magnitude Selection

<FC-BIAS-MAGNITUDE>

The chroma bias magnitude is `half = 1 << (cfg.bits_per_component - 1)` for the 16-bpc path and `2 * half = 1 << cfg.bits_per_component` for the non-16-bpc path, so increasing the configured component depth doubles the non-16-bpc bias.

**Check points:**
- <CK-BIAS-DOUBLE> Compare lane 1 for the same `co` at two adjacent non-16 depths; expect the added bias to double between them.
- <CK-BIAS-BOUNDARY> At `cfg.bits_per_component = 15`, expect the non-16 bias to be 32768, the largest pre-16 value.
- <CK-BIAS-16-EQUIV> Compare the 16-bpc bias of 32768 added to the rounded half-difference against the non-16 formula evaluated at the same depth, and expect the 16-bpc path to use rounding and upper saturation instead of the unrounded full difference.

### Configuration Gating

<FG-CONFIG-GATING>

- **Overview**: Covers which runtime configuration fields select behavior and how their values gate the transform versus the passthrough path.
- **Execution Flow**: The transform block is entered only when `cfg.convert_rgb != 0`; any nonzero value selects the transform and zero selects passthrough for lanes 0 through 2. Within the transform, `cfg.bits_per_component` selects the 16-bpc chroma expression versus the non-16-bpc expression and sets the bias magnitude. No other `cfg_t` member affects any output (`fm_agent/extracted_functions/rtl/dsce_pixel_frontend-sv/dsce_pixel_frontend.sv:19,25-29`).
- **Boundaries and Exceptions**: There is no validity checking, clamping of configuration values, or default substitution. `cfg.convert_rgb` is tested for inequality against zero rather than equality against one, so values other than 1 also enable the transform. `cfg.bits_per_component` is used directly as a shift amount; depth 0 is outside the specified contract because it implies a negative shift.
- **Performance and Constraints**: Configuration is sampled combinationally on every evaluation; there is no configuration register, shadow copy, or update handshake, so a changing `cfg` can change the outputs in the same evaluation.

#### Convert-RGB Gate

<FC-CONVERT-GATE>

`cfg.convert_rgb == 0` selects passthrough for all four lanes, while `cfg.convert_rgb != 0` selects the transform for lanes 0 through 2 and leaves lane 3 as passthrough.

**Check points:**
- <CK-CONVERT-ZERO> With `cfg.convert_rgb = 0`, expect all four sample lanes to equal the zero-extended pixel values regardless of `cfg.bits_per_component`.
- <CK-CONVERT-ONE> With `cfg.convert_rgb = 1` and pixel lanes that make the transform differ from passthrough, expect lanes 0 through 2 to carry transform results and lane 3 to remain passthrough.
- <CK-CONVERT-NONONE> With `cfg.convert_rgb` set to a nonzero value other than 1, expect the same transform behavior as for 1, confirming the gate is a nonzero test.

#### Component-Depth Select

<FC-BPC-SELECT>

`cfg.bits_per_component == 16` selects the rounded, upper-saturated chroma expressions; every other supported depth selects the unrounded biased-difference expressions with bias `1 << cfg.bits_per_component`.

**Check points:**
- <CK-BPC16-SELECT> With conversion enabled and `cfg.bits_per_component = 16`, expect the 16-bpc expression including `imin(65535, ...)` to govern both chroma lanes.
- <CK-BPC15-SELECT> With conversion enabled and `cfg.bits_per_component = 15`, expect the non-16 expression with bias 32768 and no upper saturation.
- <CK-BPC-UNUSED-FIELDS> Vary `cfg` members other than `convert_rgb` and `bits_per_component` while holding those two fixed; expect all sample lanes to remain unchanged.

### Signed Arithmetic and Output Encoding

<FG-ARITHMETIC-ENCODING>

- **Overview**: Covers the signed 32-bit arithmetic semantics, arithmetic right shifts, and the mapping of signed results onto the unsigned 32-bit sample lanes.
- **Execution Flow**: Pixel lanes are zero-extended to signed 32-bit values before subtraction. All differences, midpoints, biases, and sums are computed in signed 32-bit precision. Right shifts of signed values are arithmetic, rounding toward negative infinity. Signed results assigned to the unsigned sample lanes retain their 32-bit two's-complement bit pattern (`fm_agent/extracted_functions/rtl/dsce_pixel_frontend-sv/dsce_pixel_frontend.sv:9,20-30`).
- **Boundaries and Exceptions**: No overflow trap, clamp, or error flag exists for signed intermediate overflow; the contract is the 32-bit two's-complement result of the specified operations. No value is masked to 16 bits before assignment in the non-16-bpc chroma path. Lane 0 is likewise not explicitly saturated, though its arithmetic range for legal 16-bit inputs is 0 to 65535.
- **Performance and Constraints**: Arithmetic is combinational and performed independently for the luma and chroma paths; no rounding mode other than arithmetic right shift is applied.

#### Arithmetic Shift Semantics

<FC-ARITH-SHIFT>

Every `>>> 1` operation on a signed value computes floor division by two, so a negative odd value rounds toward negative infinity rather than toward zero.

**Check points:**
- <CK-SHIFT-NEG-ODD> Apply a negative odd difference; expect the shifted value to be the next lower integer, e.g. `-5 >>> 1` equals `-3`.
- <CK-SHIFT-NEG-EVEN> Apply a negative even difference; expect the shifted value to be the exact half, e.g. `-4 >>> 1` equals `-2`.
- <CK-SHIFT-POS-ODD> Apply a positive odd difference; expect the shifted value to be the floor, e.g. `5 >>> 1` equals `2`.

#### Two's-Complement Output Encoding

<FC-TWOS-COMPLEMENT>

A negative signed transform result assigned to an output lane appears as its 32-bit two's-complement pattern, with bits 31:16 set to ones for small negative values rather than clamped to zero.

**Check points:**
- <CK-NEG-CODED> With the non-16-bpc path configured and a difference that makes the biased chroma result negative, expect the sample lane to equal the 32-bit two's-complement encoding of that negative value.
- <CK-POS-UNCHANGED> With a positive non-16-bpc chroma result below 65536, expect bits 31:16 to be zero and the numeric lane value to equal the arithmetic result.
- <CK-LANE0-UNSIGNED-RANGE> With legal 16-bit pixel inputs and conversion enabled, expect lane 0 to lie in 0 to 65535 with no wrapped or sign-extended pattern.

### Verification API

<FG-API>

- **Overview**: Covers the testbench-facing API needed to verify the module: a driver for `cfg` and `pixels`, a reference-model hook that mirrors the specified equations, a monitor that samples the four output lanes, and combinational-stability checks.
- **Execution Flow**: The driver establishes `cfg` and `pixels`, waits for combinational settling, and samples `samples`. The reference model computes expected lane values from the same inputs using the specified integer equations. The monitor publishes the observed four-lane word with the associated input stimulus for comparison.
- **Boundaries and Exceptions**: Because there is no clock or reset, the API must not wait for a clock edge or drive reset; it must allow sufficient combinational settling after each input change. Undefined configurations, such as `cfg.bits_per_component < 1`, must not be driven by the API.
- **Performance and Constraints**: The API is cycle-agnostic and can apply a new stimulus on every evaluation; no handshake or backpressure coordination is required.

#### Configuration and Pixel Driver

<FC-API-DRIVE>

The driver applies a complete `cfg_t` value and a four-lane 16-bit pixel word, holds them stable until the outputs are sampled, and supports independent variation of `cfg.convert_rgb`, `cfg.bits_per_component`, and each pixel lane.

**Check points:**
- <CK-API-CFG-DRIVE> Drive a specified `cfg_t` with chosen `convert_rgb` and `bits_per_component` values and confirm the DUT outputs respond as specified for those fields.
- <CK-API-PIXEL-DRIVE> Drive each pixel lane independently across its 16-bit range and confirm each lane's contribution is observable on the expected output lane.

#### Reference-Model Hook

<FC-API-REFMODEL>

The reference model computes expected `samples` solely from the current `cfg` and `pixels`, implementing the passthrough, luma, mid, `cg`, and both chroma-depth equations with signed 32-bit arithmetic.

**Check points:**
- <CK-API-MODEL-PASS> Compare the reference model against the DUT with `cfg.convert_rgb = 0` over randomized pixel words; expect exact equality on all four lanes.
- <CK-API-MODEL-CONVERT> Compare the reference model against the DUT with `cfg.convert_rgb != 0` for both the 16-bpc and non-16-bpc branches over randomized pixel words; expect exact 32-bit equality.

#### Output Monitor

<FC-API-MONITOR>

The monitor samples all four 32-bit output lanes after combinational settling and records them together with the applied `cfg.convert_rgb`, `cfg.bits_per_component`, and pixel word.

**Check points:**
- <CK-API-MONITOR-LANES> Confirm the monitor captures all four lanes without lane reordering or truncation.
- <CK-API-MONITOR-ATTR> Confirm each captured output word is associated with the exact input stimulus that produced it.

#### Combinational Stability Check

<FC-API-STABILITY>

With inputs held constant, repeated sampling of `samples` returns identical values; when an input changes, the outputs are re-evaluated without any clocked enable.

**Check points:**
- <CK-API-STABLE> Hold `cfg` and `pixels` constant across multiple samples; expect all four output lanes to remain unchanged.
- <CK-API-RECOMPUTE> Change one input after a stable sample; expect at least the dependent output lane to update without any clock edge.

## Subcomponent Description

None. `dsce_pixel_frontend` instantiates no submodule. Its only external design dependencies are the `dsce_types_pkg::cfg_t` type definition and the `dsce_math_pkg::imin` combinational function, neither of which is a hardware submodule.

## Configuration Registers and Storage
| Register Name/Address | Access Attribute | Bit Field | Default | Description | Read/Write Side Effects |
| ------------- | -------- | ---- | ------ | ---- | ---------- |
| None | N/A | N/A | N/A | No addressable register, memory, queue, or storage element exists in the module. | N/A |

- **Register Map Base Address**: No direct bus interface.
- **Configuration Flow**: Configuration is supplied entirely through the combinational `cfg` input port on every evaluation. There is no reset value, shadow register, or write sequence. `cfg.convert_rgb` selects passthrough when zero and the transform when nonzero; `cfg.bits_per_component` selects the 16-bpc chroma path at exactly 16 and otherwise sets the non-16-bpc bias magnitude. All other `cfg_t` members are irrelevant to this module's outputs but determine the packed port width and the bit positions of the two fields that are read.

## Reset and Error Handling
- **Reset Behavior**: None. The module has no reset port and no sequential state. Outputs are combinational functions of the current inputs; there is no defined reset value, reset polarity, or post-reset transaction acceptance behavior. Before inputs are driven, output values are not specified by the module.
- **Error Reporting**: None. The module has no error, fault, timeout, retry, mismatch, or status output, and it performs no validation of `cfg` or pixel values.
- **Self-Recovery Strategy**: None. There is no retry, replay, drain, flush, or clear mechanism because there is no state or transaction tracking.

## Parameterization and Configurable Features
- **Module Parameters**:

  | Parameter Name | Type/Range | Default | Functional Effect |
  | ------ | ------------- | ------ | -------- |
  | None | N/A | N/A | The module has no parameter, localparam, or generate-time configuration. |

- **Runtime Configuration**: `cfg.convert_rgb` is a signed 32-bit configuration field: zero selects passthrough for all lanes, any nonzero value selects the transform for lanes 0 through 2. `cfg.bits_per_component` is a signed 32-bit configuration field: the value 16 selects the 16-bpc rounded and upper-saturated chroma path, every other supported value (at least 1) selects the non-16-bpc biased-difference path and sets the bias to `1 << bits_per_component`. The packed `cfg_t` layout, including the positions of these fields, is fixed by `dsce_types_pkg` and is part of the interface contract.
- **Compile Macros/Generation Options**: None. There are no `define` macros, `ifdef` branches, includes, generate blocks, interfaces, modports, or timescale directives in the module.

## Verification Requirements and Coverage Suggestions
- **Functional Coverage Points**: Cover both values of the convert gate (zero and nonzero, including a nonzero value other than 1); the 16-bpc path and at least one non-16-bpc path; positive, zero, and negative `co` and `cg`; even and odd midpoint sums; the 16-bpc upper saturation boundary and natural lower bound; lane 3 invariance across all configurations; zero and maximum pixel values; and randomized pixel words checked against an independent reference model.
- **Constraints and Assumptions**: Hold `cfg` and `pixels` stable while sampling the combinational outputs. Drive `cfg.bits_per_component` only at supported depths of at least 1, and drive `cfg.convert_rgb` as a full 32-bit value to exercise the nonzero test. Do not expect any handshake, clock edge, reset, or multi-cycle latency; sample after combinational settling. Pixel values wider than the configured component depth are legal at the port but exercise the unsaturated arithmetic behavior rather than the nominal in-range result.
- **Test Interfaces**: A `cfg`/`pixels` driver, a combinational reference model implementing the specified equations in signed 32-bit arithmetic, a four-lane `samples` monitor that records inputs with outputs, and assertions for passthrough equality, lane 3 invariance, 16-bpc upper limit, nonzero convert gating, and two's-complement encoding of negative results.
