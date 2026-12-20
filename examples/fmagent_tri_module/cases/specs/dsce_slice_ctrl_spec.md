# dsce_slice_ctrl Specification Document

> This document describes the specification of the `dsce_slice_ctrl` chip verification target. Keep the technical language precise, well-organized, and easy to reuse for verification. If an item does not exist, explicitly write "None" or "TBD"; do not delete the section.

## Introduction

- **Design Background**: `dsce_slice_ctrl` is a control and status block in the Display Stream Compression Encoder (DSCE) slice pipeline. It exposes no pixel or coded-data bus. Upstream logic supplies the packed slice configuration and single-bit event levels; downstream logic consumes the public `phase` output and the position outputs `group_base`, `row`, and `sample_index`. The module has no child modules and no peer modules in the assigned source set. `dsce_types_pkg` provides the `cfg_t` and `phase_t` declarations used at its ports.
- **Design Goals**: The module sequences one slice from an accepted start request through line loading, row and group traversal, sample traversal, a variable-length-coding push handshake, group-rate advance, end-of-slice drain, finalization, and output drain completion. It exposes the current phase and the current row, group base, and sample position as registered outputs. It also provides a global fault override that forces the public phase to `FAULT` and holds it until reset.

## Terms and Abbreviations in RTL Code

| Abbreviation | Full Term | Description |
| ---- | ---- | ---- |
| DSCE | Display Stream Compression Encoder | The encoder subsystem that contains this slice controller. |
| VLC | Variable-Length Coding | The coding stage whose push-ready handshake gates the commit step of one group. |
| VBR | Variable Bit Rate | The rate-control mode selected by `cfg.vbr_enable` that adds a drain step before finalization. |
| 4:2:2 | Chroma subsampling with two chroma samples per two luma samples | Selected by `cfg.native_422`; a nonzero value halves the derived slice width. |
| 4:2:0 | Chroma subsampling with one chroma sample per two luma samples per two rows | Selected by `cfg.native_420`; a nonzero value halves the derived slice width. |
| Slice | One coded rectangular region | One start-to-complete control sequence covering `cfg.slice_height` rows. |
| Group | A set of up to three consecutive sample positions | The unit whose base index is carried by `group_base` and advanced in steps of three within a row. |
| Sample index | Position of a sample within a group | The 2-bit `sample_index` output, ranging from 0 to at most 2 within one group. |
| `phase_t` | Phase enumeration type | The public 5-bit enumeration type of the `phase` output; its values are public status codes. |
| `cfg_t` | Slice configuration record | The packed configuration input record declared by `dsce_types_pkg`. |

## RTL Source Files

File list:
- `fm_agent/extracted_functions/rtl/dsce_slice_ctrl-sv/dsce_slice_ctrl.sv`: the single SystemVerilog module `dsce_slice_ctrl`; it declares the clocked output process, the derived-width expression, and no child instances.
- `rtl/dsce_types_pkg.sv`: compile-time type context only; it declares the packed configuration record `cfg_t` and the 5-bit enumeration `phase_t` imported by the module. It is not a hardware submodule of `dsce_slice_ctrl`.

## Top-Level Interface Overview

- **Module Name**: `dsce_slice_ctrl`
- **Port List**:

  | Signal Name | Direction | Width/Type | Reset Value | Description |
  | ------ | ---- | -------- | ------ | ---- |
  | `clk` | input | 1 | N/A | Clock signal; all outputs change only on its rising edge. |
  | `rst_n` | input | 1 | N/A | Active-low synchronous reset; sampled only on the rising edge of `clk`. |
  | `start` | input | 1 | N/A | Start request; accepted only while `phase` reports `IDLE`. |
  | `cfg` | input | `dsce_types_pkg::cfg_t` (packed record) | N/A | Slice configuration; only `slice_width`, `native_422`, `native_420`, `slice_height`, and `vbr_enable` affect outputs. |
  | `line_full` | input | 1 | N/A | Line-load level; qualifies the move out of `LOAD`. |
  | `prediction_valid` | input | 1 | N/A | Prediction qualifier used at `GROUP_INIT` for nonzero rows. |
  | `mux_push_ready` | input | 1 | N/A | Push-ready level; qualifies the move out of `VLC_UNIT`. |
  | `mux_drained` | input | 1 | N/A | Mux drain level; qualifies the move out of `FLUSH_WAIT`. |
  | `drain_complete` | input | 1 | N/A | VBR drain completion level; qualifies the move out of `VBR_DRAIN`. |
  | `output_drained` | input | 1 | N/A | Output drain completion level; qualifies the move out of `OUTPUT_DATA`. |
  | `fault` | input | 1 | N/A | Global fault override; forces `phase` to `FAULT` at every sampled rising edge while high. |
  | `phase` | output | `dsce_types_pkg::phase_t` (5-bit enumeration) | `IDLE` | Public phase status code of the slice sequence. |
  | `group_base` | output | 16 | 0 | Base index of the current group within the current row. |
  | `row` | output | 16 | 0 | Current row index within the slice. |
  | `sample_index` | output | 2 | 0 | Current sample position within the current group. |

- **Clock and Reset Requirements**: There is one clock domain, `clk`. `rst_n` is active-low and synchronous: the only sequential process is sensitive to the rising edge of `clk`, and the reset test is the first condition inside that process. There is no asynchronous reset path. On a rising edge with `rst_n` low, `phase` becomes `IDLE`, `group_base` becomes 0, `row` becomes 0, and `sample_index` becomes 0. Only these four registered outputs have reset values; the derived width is combinational and has no reset value.
- **External Dependencies**: All single-bit inputs are sampled only on rising clock edges, and the module drives no acknowledgement, ready, valid, credit, tag, or data output in response. Each handshake input is consumed in exactly one public phase. One slice sequence may be outstanding at a time. `cfg` is read combinationally at the comparisons that use it and is not shadowed or validated. The source does not define which upstream unit produces any event level or whether the levels are pulses or held values; a held level is observed at every rising edge until the qualified move occurs.

## Functional Description

The module is a single, non-overlapping control sequencer with four registered outputs. Every behavior below is stated as a trigger sampled at a rising clock edge with `rst_n` high and `fault` low, unless the Global Fault Override or Reset Behavior group states otherwise, followed by the resulting public output values. Position outputs that are not named in a rule hold their previous values.

### Slice Sequence Control

<FG-SLICE-SEQUENCE>

- **Overview**: This group covers the slice-level progression from an accepted start request through line loading, row advance, and the unqualified one-edge phase moves. It covers the public outputs `phase`, `group_base`, `row`, and `sample_index` and the inputs `start` and `line_full`.
- **Execution Flow**: Acceptance of `start` while `phase` reports `IDLE` moves the sequence to `LOAD` and clears all three position outputs. `LOAD` waits for `line_full` and then moves to `GROUP_INIT`. After each completed row, the sequence either advances `row` and reloads a line or proceeds to the end-of-slice drain path. The unqualified steps `VLC_INIT` to `VLC_UNIT`, `COMMIT` to `RATE`, `FINALIZE` to `OUTPUT_DATA`, and `COMPLETE` to `IDLE` each take exactly one rising edge.
- **Boundaries and Exceptions**: `start` has an effect only while `phase` reports `IDLE`; in every other phase it is ignored. `COMPLETE` to `IDLE` does not clear `group_base`, `row`, or `sample_index`, so the position outputs retain their final slice values until a new start is accepted. There is no timeout on any wait condition.
- **Performance and Constraints**: At most one transition occurs per rising clock edge. A qualified move takes one clock; a wait condition can hold the phase and all position outputs for an unbounded number of clocks. The sequence cannot overlap two slices or two groups.

#### Start Acceptance

<FC-START-ACCEPT>

With `rst_n` high and `fault` low, when a rising edge samples `phase` reporting `IDLE` and samples `start` high, the next `phase` value is `LOAD`, and `group_base`, `row`, and `sample_index` all become 0. When the same edge samples `start` low, all four outputs hold. Sampling `start` high while `phase` reports any value other than `IDLE` produces no change in `phase`, `group_base`, `row`, or `sample_index`. Source: `rtl/dsce_slice_ctrl.sv:32-37`.

**Check points:**
- <CK-START-ACCEPT> Drive `phase` at `IDLE`, `start` high, with `group_base`, `row`, and `sample_index` at nonzero values; on the next rising edge `phase` must be `LOAD` and all three position outputs must be 0.
- <CK-START-IDLE-HOLD> Drive `phase` at `IDLE` with `start` low for at least two consecutive rising edges; `phase` must remain `IDLE` and all three position outputs must retain their values.
- <CK-START-IGNORED> While `phase` reports a reachable value other than `IDLE`, hold `start` high for at least two rising edges; `phase` and all three position outputs must follow the rules for that phase and must not restart at `LOAD`.

#### Line Load Wait

<FC-LINE-LOAD>

While `phase` reports `LOAD`, a rising edge that samples `line_full` low leaves `phase` at `LOAD` and leaves `group_base`, `row`, and `sample_index` unchanged. A rising edge that samples `line_full` high changes `phase` to `GROUP_INIT` and leaves `group_base`, `row`, and `sample_index` unchanged. Source: `rtl/dsce_slice_ctrl.sv:38`.

**Check points:**
- <CK-LINE-WAIT> With `phase` at `LOAD` and `line_full` low for at least three rising edges, `phase` must remain `LOAD` and all three position outputs must hold.
- <CK-LINE-ACCEPT> With `phase` at `LOAD` and `line_full` high at a rising edge, `phase` must be `GROUP_INIT` on the next edge and all three position outputs must be unchanged from the previous edge.

#### Row Advance and Line End

<FC-LINE-ADVANCE>

While `phase` reports `NEXT_LINE`, a rising edge that samples `row + 1` not equal to `cfg.slice_height` changes `phase` to `LOAD`, increments `row` by 1 with 16-bit arithmetic, and clears `group_base` to 0; `sample_index` is unchanged. A rising edge that samples `row + 1` equal to `cfg.slice_height` changes `phase` to `FLUSH_WAIT` and leaves `row`, `group_base`, and `sample_index` unchanged. Source: `rtl/dsce_slice_ctrl.sv:58-65`.

**Check points:**
- <CK-ROW-INCREMENT> With `phase` at `NEXT_LINE`, `row` at 0, `group_base` nonzero, and `cfg.slice_height` at 3, one rising edge must produce `phase` = `LOAD`, `row` = 1, and `group_base` = 0.
- <CK-LAST-LINE-END> With `phase` at `NEXT_LINE`, `row + 1` equal to `cfg.slice_height`, and `group_base` nonzero, one rising edge must produce `phase` = `FLUSH_WAIT` with `row` and `group_base` unchanged.

#### Unqualified Phase Progress

<FC-PHASE-PROGRESS>

With `rst_n` high and `fault` low, the phase moves `VLC_INIT` to `VLC_UNIT`, `COMMIT` to `RATE`, `FINALIZE` to `OUTPUT_DATA`, and `COMPLETE` to `IDLE` on the next rising edge without any external qualification; the handshake levels `mux_push_ready`, `mux_drained`, `drain_complete`, and `output_drained` are not consulted for these four moves. `group_base`, `row`, and `sample_index` hold on each of these moves. Source: `rtl/dsce_slice_ctrl.sv:48-70`.

**Check points:**
- <CK-UNCONDITIONAL-VLC> With `phase` at `VLC_INIT` and all handshake inputs low, one rising edge must produce `phase` = `VLC_UNIT` with all position outputs unchanged.
- <CK-UNCONDITIONAL-COMMIT> With `phase` at `COMMIT`, `mux_push_ready` low, and `mux_drained` low, one rising edge must produce `phase` = `RATE` with all position outputs unchanged.
- <CK-UNCONDITIONAL-FINALIZE> With `phase` at `FINALIZE` and `drain_complete` and `output_drained` both low, one rising edge must produce `phase` = `OUTPUT_DATA` with all position outputs unchanged.
- <CK-UNCONDITIONAL-COMPLETE> With `phase` at `COMPLETE` and `start` low, one rising edge must produce `phase` = `IDLE`; `group_base`, `row`, and `sample_index` must retain their pre-edge values rather than being cleared.

### Group and Sample Traversal

<FG-GROUP-ROW>

- **Overview**: This group covers the per-group gate at `GROUP_INIT` and the sample walk at `PREDICT` using `row`, `prediction_valid`, `sample_index`, `group_base`, and the derived width. It covers the 2-bit `sample_index` output and the conditions that end a group.
- **Execution Flow**: `GROUP_INIT` is gated by the row-zero exception or by `prediction_valid`; an accepted gate clears `sample_index` and moves to `PREDICT`. `PREDICT` either increments `sample_index` or ends the group and moves to `VLC_INIT` when the sample position reaches 2 or reaches the derived width boundary.
- **Boundaries and Exceptions**: A nonzero row with `prediction_valid` low holds both `phase` and `sample_index` indefinitely; there is no timeout. The width-boundary termination does not increment `sample_index`, so the value presented at `VLC_INIT` is the last reached position. `group_base` and `row` are not modified by either move in this group.
- **Performance and Constraints**: One sample position is visited per clock while `sample_index` increments. The group contains at most three positions (indices 0, 1, and 2), and a width boundary can terminate the group before index 2 is reached.

#### Predict Gate at Group Init

<FC-PREDICT-SAMPLES>

With `rst_n` high and `fault` low, at a rising edge where `phase` reports `GROUP_INIT`: if `row` equals 0 or `prediction_valid` is sampled high, the next `phase` value is `PREDICT` and `sample_index` becomes 0; if `row` is nonzero and `prediction_valid` is low, `phase` remains `GROUP_INIT` and `sample_index` retains its previous value. In all four combinations, `group_base` and `row` remain unchanged. Source: `rtl/dsce_slice_ctrl.sv:39-42`.

**Check points:**
- <CK-PREDICT-GATE> Check all four cases with `rst_n` high and `fault` low: (1) `row == 0` and `prediction_valid == 0` — `phase` becomes `PREDICT` on the next rising edge and `sample_index` becomes 0; (2) `row == 0` and `prediction_valid == 1` — `phase` becomes `PREDICT` and `sample_index` becomes 0; (3) `row > 0` and `prediction_valid == 0` — `phase` remains `GROUP_INIT` and `sample_index` retains its previous value; (4) `row > 0` and `prediction_valid == 1` — `phase` becomes `PREDICT` and `sample_index` becomes 0. In all four cases `group_base` and `row` must be unchanged.

#### Sample Position Walk

<FC-SAMPLE-WALK>

While `phase` reports `PREDICT`, a rising edge that samples `sample_index` equal to 2, or samples `group_base + sample_index + 1` equal to the derived width, changes `phase` to `VLC_INIT` and leaves `sample_index` unchanged. Any other rising edge at `PREDICT` increments `sample_index` by 1 and leaves `phase` at `PREDICT`. `group_base` and `row` hold in both cases. Source: `rtl/dsce_slice_ctrl.sv:43-47`.

**Check points:**
- <CK-SAMPLE-INCREMENT> With `phase` at `PREDICT`, `group_base` at 0, derived width at 8, and `sample_index` at 1, one rising edge must produce `sample_index` = 2 and `phase` must remain `PREDICT`.
- <CK-SAMPLE-LIMIT> With `phase` at `PREDICT`, `sample_index` at 2, and `group_base + 3` less than the derived width, one rising edge must produce `phase` = `VLC_INIT` with `sample_index` still 2.
- <CK-WIDTH-BOUNDARY> With `phase` at `PREDICT`, `group_base` at 3, derived width at 5, and `sample_index` at 1, one rising edge must produce `phase` = `VLC_INIT` with `sample_index` still 1, because `3 + 1 + 1` equals the width before index 2 is reached.

### Group Rate Advance

<FG-GROUP-RATE>

- **Overview**: This group covers the single group-base update at `RATE` and the decision between starting another group in the same row and ending the row. It covers the 16-bit `group_base` output and the comparison against the derived width.
- **Execution Flow**: At `RATE`, `group_base + 3` is compared with the derived width. If the sum is strictly less than the width, `group_base` advances by 3 and the sequence returns to `GROUP_INIT` for the next group. Otherwise `group_base` holds and the sequence moves to `NEXT_LINE`.
- **Boundaries and Exceptions**: The equality case `group_base + 3 == width` takes the row-end branch, not the advance branch. `group_base` advances by exactly 3 and never by another amount. `row` and `sample_index` are not modified at `RATE`.
- **Performance and Constraints**: Exactly one group-base update can occur per visit to `RATE`. The number of groups per row is therefore determined by the derived width and the strict comparison boundary.

#### Group Base Increment

<FC-GROUP-INCREMENT>

While `phase` reports `RATE`, a rising edge that samples `group_base + 3` strictly less than the derived width changes `group_base` to `group_base + 3` with 16-bit arithmetic and changes `phase` to `GROUP_INIT`; `row` and `sample_index` hold. A rising edge that samples `group_base + 3` greater than or equal to the derived width leaves `group_base` unchanged and changes `phase` to `NEXT_LINE`; `row` and `sample_index` hold. Source: `rtl/dsce_slice_ctrl.sv:51-57`.

**Check points:**
- <CK-GROUP-ADVANCE> With `phase` at `RATE`, `group_base` at 0, and derived width at 8, one rising edge must produce `phase` = `GROUP_INIT` and `group_base` = 3.
- <CK-GROUP-END> With `phase` at `RATE`, `group_base` at 6, and derived width at 8, one rising edge must produce `phase` = `NEXT_LINE` and `group_base` must remain 6.
- <CK-GROUP-BOUNDARY> With `phase` at `RATE`, `group_base` at 3, and derived width at 6, one rising edge must produce `phase` = `NEXT_LINE` and `group_base` must remain 3, because the sum equals the width.

### VLC Push Handshake

<FG-VLC-HANDSHAKE>

- **Overview**: This group covers the single wait point at `VLC_UNIT`, where the `mux_push_ready` level qualifies the move to `COMMIT`. The module transfers no payload and produces no acknowledgement.
- **Execution Flow**: While `phase` reports `VLC_UNIT`, `mux_push_ready` is sampled at each rising edge. A high sample advances the phase to `COMMIT`; a low sample holds the phase and all position outputs.
- **Boundaries and Exceptions**: There is no timeout and no abort path other than `fault` and reset. `mux_push_ready` is not examined in any other phase. The module emits no data, tag, or credit associated with this handshake.
- **Performance and Constraints**: Exactly one accept can occur per group iteration. The wait can last an unbounded number of clocks, and no other group can start while the wait is active.

#### Push Wait and Accept

<FC-VLC-PUSH>

While `phase` reports `VLC_UNIT`, a rising edge that samples `mux_push_ready` high changes `phase` to `COMMIT` and holds `group_base`, `row`, and `sample_index`; a rising edge that samples `mux_push_ready` low holds `phase` at `VLC_UNIT` and holds all three position outputs. Source: `rtl/dsce_slice_ctrl.sv:49`.

**Check points:**
- <CK-VLC-WAIT> With `phase` at `VLC_UNIT` and `mux_push_ready` low for at least three consecutive rising edges, `phase` must remain `VLC_UNIT` and all position outputs must hold.
- <CK-VLC-ACCEPT> With `phase` at `VLC_UNIT` and `mux_push_ready` high at a rising edge, `phase` must be `COMMIT` on the next edge with all position outputs unchanged.

### Flush and Output Drain

<FG-FLUSH-OUTPUT>

- **Overview**: This group covers the end-of-slice drain path: the `FLUSH_WAIT` gate on `mux_drained`, the optional `VBR_DRAIN` gate on `drain_complete` selected by `cfg.vbr_enable`, and the `OUTPUT_DATA` gate on `output_drained`. It covers the `phase` output and the `vbr_enable` configuration field.
- **Execution Flow**: At `FLUSH_WAIT`, `mux_drained` high selects `VBR_DRAIN` when `cfg.vbr_enable` is nonzero and selects `FINALIZE` when it is zero. When `VBR_DRAIN` is selected, `drain_complete` high moves the phase to `FINALIZE`. At `OUTPUT_DATA`, `output_drained` high moves the phase to `COMPLETE`.
- **Boundaries and Exceptions**: Each of the three waits holds the phase and all position outputs while its level is low, with no timeout. `cfg.vbr_enable` is examined only at the `FLUSH_WAIT` decision and does not affect any earlier phase. The module performs no data replay or retry; the drain path only observes completion levels.
- **Performance and Constraints**: The `VBR_DRAIN` step is present only when `cfg.vbr_enable` is nonzero and costs at least one clock when present. The drain path can hold indefinitely on any of the three levels.

#### Flush Gate and VBR Selection

<FC-FLUSH-DRAIN>

While `phase` reports `FLUSH_WAIT`, a rising edge that samples `mux_drained` low leaves `phase` at `FLUSH_WAIT` and holds `group_base`, `row`, and `sample_index`. A rising edge that samples `mux_drained` high changes `phase` to `VBR_DRAIN` when `cfg.vbr_enable` is nonzero and to `FINALIZE` when `cfg.vbr_enable` is zero; all three position outputs hold in both cases. Source: `rtl/dsce_slice_ctrl.sv:66`.

**Check points:**
- <CK-FLUSH-WAIT> With `phase` at `FLUSH_WAIT`, `mux_drained` low for at least three rising edges, and `cfg.vbr_enable` nonzero, `phase` must remain `FLUSH_WAIT` and all position outputs must hold.
- <CK-FLUSH-VBR-PATH> With `phase` at `FLUSH_WAIT`, `cfg.vbr_enable` nonzero, and `mux_drained` high at a rising edge, `phase` must be `VBR_DRAIN` on the next edge with all position outputs unchanged.
- <CK-FLUSH-NO-VBR-PATH> With `phase` at `FLUSH_WAIT`, `cfg.vbr_enable` zero, and `mux_drained` high at a rising edge, `phase` must be `FINALIZE` on the next edge with all position outputs unchanged.

#### VBR Drain Completion

<FC-VBR-DRAIN>

While `phase` reports `VBR_DRAIN`, a rising edge that samples `drain_complete` high changes `phase` to `FINALIZE` and holds `group_base`, `row`, and `sample_index`; a rising edge that samples `drain_complete` low holds `phase` at `VBR_DRAIN` and holds all three position outputs. Source: `rtl/dsce_slice_ctrl.sv:67`.

**Check points:**
- <CK-VBR-WAIT> With `phase` at `VBR_DRAIN` and `drain_complete` low for at least three rising edges, `phase` must remain `VBR_DRAIN` and all position outputs must hold.
- <CK-VBR-DONE> With `phase` at `VBR_DRAIN` and `drain_complete` high at a rising edge, `phase` must be `FINALIZE` on the next edge with all position outputs unchanged.

#### Output Drain Completion

<FC-OUTPUT-DRAIN>

While `phase` reports `OUTPUT_DATA`, a rising edge that samples `output_drained` high changes `phase` to `COMPLETE` and holds `group_base`, `row`, and `sample_index`; a rising edge that samples `output_drained` low holds `phase` at `OUTPUT_DATA` and holds all three position outputs. Source: `rtl/dsce_slice_ctrl.sv:69`.

**Check points:**
- <CK-OUTPUT-WAIT> With `phase` at `OUTPUT_DATA` and `output_drained` low for at least three rising edges, `phase` must remain `OUTPUT_DATA` and all position outputs must hold.
- <CK-OUTPUT-DONE> With `phase` at `OUTPUT_DATA` and `output_drained` high at a rising edge, `phase` must be `COMPLETE` on the next edge with all position outputs unchanged.

### Width and Configuration Use

<FG-WIDTH-CONFIG>

- **Overview**: This group covers the derivation of the internal comparison width from `cfg.slice_width`, `cfg.native_422`, and `cfg.native_420`, and the rule that the remaining `cfg` fields do not affect observable behavior. The width gates the `PREDICT` termination comparison and the `RATE` group-end comparison.
- **Execution Flow**: The width is recomputed combinationally from the current `cfg` value. With both native-mode flags zero, the width equals `cfg.slice_width`; with either flag nonzero, the width equals the arithmetic right shift by one of `cfg.slice_width`. The resulting width is used directly by the `PREDICT` and `RATE` comparisons on the next sampled edge.
- **Boundaries and Exceptions**: `cfg.simple_422` does not participate in the width expression. No configuration field is validated, clamped, or registered; the module defines no behavior for widths that produce a negative or otherwise unusable comparison bound. A changed `cfg` takes effect at the next comparison without any handshake or reload.
- **Performance and Constraints**: The width is a pure combinational function of the current `cfg` input and has no reset value. The two native-mode flags have equal effect, and a nonzero value in either one enables the shift.

#### Derived Comparison Width

<FC-DERIVED-WIDTH>

The comparison width equals `cfg.slice_width` when both `cfg.native_422` and `cfg.native_420` are zero, and equals the two's-complement arithmetic right shift by one of `cfg.slice_width` when either or both flags are nonzero. This width is the right-hand operand of the `PREDICT` termination comparison `group_base + sample_index + 1 == width` and of the `RATE` comparison `group_base + 3 >= width`. Source: `rtl/dsce_slice_ctrl.sv:19-20,44,52`.

**Check points:**
- <CK-WIDTH-DIRECT> With `cfg.slice_width` = 4 and both native flags zero, from `phase` = `PREDICT`, `group_base` = 0, and `sample_index` = 1, one rising edge must increment `sample_index` to 2 and keep `phase` = `PREDICT`; with the width shifted to 2 the same edge would instead terminate the group.
- <CK-WIDTH-NATIVE-422> With `cfg.slice_width` = 4 and `cfg.native_422` = 1, from `phase` = `PREDICT`, `group_base` = 0, and `sample_index` = 1, one rising edge must produce `phase` = `VLC_INIT` with `sample_index` still 1, because the derived width is 2 and `0 + 1 + 1` equals it.
- <CK-WIDTH-NATIVE-420> With `cfg.slice_width` = 4 and `cfg.native_420` = 1, from `phase` = `PREDICT`, `group_base` = 0, and `sample_index` = 1, one rising edge must produce `phase` = `VLC_INIT` with `sample_index` still 1, because the derived width is 2.
- <CK-WIDTH-BOTH-FLAGS> With `cfg.slice_width` = 4 and both `cfg.native_422` and `cfg.native_420` = 1, from `phase` = `PREDICT`, `group_base` = 0, and `sample_index` = 1, one rising edge must produce `phase` = `VLC_INIT` with `sample_index` still 1, confirming that either flag alone enables a single shift and the two do not compound.

#### Configuration Fields Without Effect

<FC-UNUSED-CONFIG>

For a fixed input sequence, changing any `cfg` field other than `cfg.slice_width`, `cfg.native_422`, `cfg.native_420`, `cfg.slice_height`, and `cfg.vbr_enable` does not change `phase`, `group_base`, `row`, or `sample_index` at any rising edge. In particular, `cfg.simple_422` has no effect on the derived width or on any output. Source: `rtl/dsce_slice_ctrl.sv:20,39,59,66`.

**Check points:**
- <CK-SIMPLE-422-IGNORED> Run two identical input sequences that differ only in `cfg.simple_422`, with both native flags zero and `cfg.slice_width` = 4; the `phase` and position output sequences must be identical, including the `PREDICT` step that increments `sample_index` from 1 to 2.
- <CK-OTHER-FIELDS-IGNORED> Run two identical input sequences that differ only in `cfg` fields outside the five that affect behavior, for example `cfg.flatness_mod` or one element of `cfg.rc_buf_thresh`; every sampled value of `phase`, `group_base`, `row`, and `sample_index` must match.

### Global Fault Override

<FG-FAULT>

- **Overview**: This group covers the global `fault` input, the absorbing `FAULT` phase value, and the replacement of an unassigned phase value by `FAULT`. It covers the `phase` output and the position outputs during fault.
- **Execution Flow**: With `rst_n` high, a rising edge that samples `fault` high forces `phase` to `FAULT` from any phase and regardless of every other input. While `phase` reports `FAULT`, each rising edge with `rst_n` high keeps it at `FAULT`. A phase value that no rule in this document produces is replaced by `FAULT` on the next rising edge with `rst_n` high and `fault` low.
- **Boundaries and Exceptions**: Entering `FAULT` does not clear `group_base`, `row`, or `sample_index`; only reset clears them. `FAULT` is absorbing: no input other than `rst_n` low exits it. There is no fault output, fault code, timeout, retry, or replay path.
- **Performance and Constraints**: The fault override takes effect on one rising edge and has priority over every normal transition. The phase remains at `FAULT` for every clock until reset is asserted.

#### Fault Override Priority

<FC-FAULT-OVERRIDE>

With `rst_n` high, a rising edge that samples `fault` high changes `phase` to `FAULT` from any current phase and regardless of `start`, `line_full`, `prediction_valid`, and all drain handshake levels. `group_base`, `row`, and `sample_index` hold their values on that edge. Source: `rtl/dsce_slice_ctrl.sv:28-30`.

**Check points:**
- <CK-FAULT-FROM-ACTIVE> With `phase` at `PREDICT`, `sample_index` nonzero, and `fault` high at a rising edge that also has `prediction_valid` high, `phase` must become `FAULT` and all position outputs must hold.
- <CK-FAULT-FROM-WAIT> With `phase` at `LOAD`, `line_full` high, and `fault` high at a rising edge, `phase` must become `FAULT` on the next edge instead of `GROUP_INIT`, and all position outputs must hold.

#### Fault Persistence

<FC-FAULT-STICKY>

While `phase` reports `FAULT` and `rst_n` is high, every rising edge leaves `phase` at `FAULT` regardless of `start`, `fault`, and all handshake levels, and leaves `group_base`, `row`, and `sample_index` unchanged. Only a rising edge with `rst_n` low exits `FAULT`. Source: `rtl/dsce_slice_ctrl.sv:71`.

**Check points:**
- <CK-FAULT-STICKY> After entering `FAULT`, hold `fault` low, `start` high, and all handshake levels high for at least four rising edges; `phase` must remain `FAULT` and all position outputs must hold on every edge.
- <CK-FAULT-NO-EXIT> From `phase` = `FAULT`, drive every normal input to a value that would otherwise cause progress, including `start` high and `output_drained` high; `phase` must remain `FAULT` until `rst_n` is driven low.

#### Unassigned Phase Replacement

<FC-ILLEGAL-PHASE>

If `phase` is observed at a value that no rule in this document produces, the next rising edge with `rst_n` high and `fault` low changes `phase` to `FAULT`; `group_base`, `row`, and `sample_index` hold. Source: `rtl/dsce_slice_ctrl.sv:72`.

**Check points:**
- <CK-FAULT-DEFAULT> Force `phase` to an unassigned `phase_t` value with `rst_n` high and `fault` low; one rising edge must produce `phase` = `FAULT` and must leave the three position outputs unchanged.

### Reset Behavior

<FG-RESET>

- **Overview**: This group covers the synchronous active-low reset and its priority over fault and every normal transition. It covers the reset values of `phase`, `group_base`, `row`, and `sample_index`.
- **Execution Flow**: A rising edge that samples `rst_n` low sets `phase` to `IDLE`, `group_base` to 0, `row` to 0, and `sample_index` to 0. This action occurs regardless of `fault` and regardless of the current phase or any handshake level.
- **Boundaries and Exceptions**: Reset is synchronous; changing `rst_n` between rising edges does not change any output. Only the four registered outputs are reset; the derived width has no reset value. Reset is the only way to leave `FAULT` and the only way to clear `group_base`, `row`, and `sample_index` other than the specific normal updates in this contract.
- **Performance and Constraints**: Reset takes effect on one rising edge and overrides every other rule in the same edge.

#### Synchronous Reset

<FC-SYNC-RESET>

On a rising edge that samples `rst_n` low, `phase` becomes `IDLE`, `group_base` becomes 0, `row` becomes 0, and `sample_index` becomes 0, independent of `fault`, `start`, `cfg`, and all handshake levels. `rst_n` is sampled only on rising edges; no output changes solely because `rst_n` changes between edges. Source: `rtl/dsce_slice_ctrl.sv:22-27`.

**Check points:**
- <CK-RESET-VALUES> From any reachable phase with nonzero `group_base`, `row`, and `sample_index`, drive `rst_n` low for one rising edge; `phase` must be `IDLE` and all three position outputs must be 0 on that edge.
- <CK-RESET-SYNCHRONOUS> Drive `rst_n` low between rising edges while all position outputs are nonzero; no output may change before the next rising edge, and on that edge `phase` must become `IDLE` with all three position outputs 0.
- <CK-RESET-OVER-FAULT> With `phase` at `FAULT` and `fault` high, drive `rst_n` low at a rising edge; `phase` must become `IDLE` and all three position outputs must be 0, demonstrating that reset overrides fault.

### Test API

<FG-API>

- **Overview**: This group covers the standard verification APIs needed for the DUT: a driver for clock, reset, configuration, and event levels; a monitor for the registered outputs; and a reference-model hook that predicts the next public output values from the sampled input history.
- **Execution Flow**: The driver applies stimulus aligned to rising clock edges; the monitor samples all four outputs at each rising edge after reset release; the reference model computes the next values from the current sampled values and the sampled inputs, and the monitor compares the prediction with the observed values.
- **Boundaries and Exceptions**: The API must support held input levels for unbounded waits, reset in any phase, fault injection in any phase, and both zero and nonzero `cfg.vbr_enable`. The API must not assume a fixed end-to-end latency.
- **Performance and Constraints**: One driver event and one monitor sample per rising edge. The monitor must record every edge, including edges where no output changes.

#### Driver API

<FC-DRIVER-API>

The driver controls `clk`, `rst_n`, `start`, all six event levels, and the packed `cfg` input. It must apply `rst_n` low for at least one rising edge before any sequence, drive each event level as a stable value across the rising edge on which it is intended to be sampled, and may hold a level across multiple edges to exercise a wait. The driver must be able to change `cfg` only at times allowed by the test scenario and must not rely on the DUT to validate `cfg`.

**Check points:**
- <CK-API-DRIVE-START> The driver can place `phase` at `IDLE`, assert `start` for exactly one rising edge, and then deassert it; the monitor must observe `phase` = `LOAD` on the following edge.
- <CK-API-DRIVE-HANDSHAKE> The driver can hold each of `line_full`, `prediction_valid`, `mux_push_ready`, `mux_drained`, `drain_complete`, and `output_drained` low for multiple edges and then raise it for one edge; each wait behavior must be exercisable independently.

#### Monitor API

<FC-MONITOR-API>

The monitor samples `phase`, `group_base`, `row`, and `sample_index` at every rising clock edge after reset release and records the sampled values together with the input values sampled on the same edge. It checks that each output change matches a rule in this document and that no output changes between rising edges.

**Check points:**
- <CK-API-MONITOR-EDGE> For a sequence covering every reachable phase, the monitor must capture one sample per rising edge and must report the edge index of every output change.
- <CK-API-MONITOR-HOLD> During a multi-edge wait with a low qualifier, the monitor must observe identical `phase` and position values on consecutive edges and must flag any change.

#### Reference Model Hook

<FC-REFERENCE-MODEL>

The reference model consumes the same sampled input history as the monitor and predicts the next `phase`, `group_base`, `row`, and `sample_index` values from the current observed values. Its prediction must use the derived-width rule and the row-zero/`prediction_valid` gate, and must give reset and fault the same priority as this contract.

**Check points:**
- <CK-API-MODEL-MATCH> For a randomized legal sequence that exercises both native-mode settings and both `cfg.vbr_enable` values, the reference model prediction must equal the monitor sample at every rising edge.
- <CK-API-MODEL-RESET-FAULT> For sequences that inject reset and fault at arbitrary phases, the reference model must predict reset values for a low `rst_n` edge and `FAULT` for a high `fault` edge before applying any normal rule.

### Subcomponent Description

None. `dsce_slice_ctrl` instantiates no hardware subcomponents. `dsce_types_pkg` supplies the `cfg_t` and `phase_t` type declarations at compile time and is not a hardware child of this module.

### Configuration Registers and Storage

| Register Name/Address | Access Attribute | Bit Field | Default | Description | Read/Write Side Effects |
| ------------- | -------- | ---- | ------ | ---- | ---------- |
| `phase` | internal | `phase_t` [4:0] | `IDLE` | Public phase status code of the slice sequence. | Updated at each rising edge per the transition rules; set to `FAULT` while `fault` is high; reset to `IDLE` by low `rst_n`. |
| `group_base` | internal | [15:0] | 0 | Base index of the current group within the current row. | Cleared by reset and by accepted `start`; cleared on row advance; incremented by 3 at `RATE` when `group_base + 3 < width`; holds otherwise. |
| `row` | internal | [15:0] | 0 | Current row index within the slice. | Cleared by reset and by accepted `start`; incremented by 1 on row advance; holds at line end and on all other edges. |
| `sample_index` | internal | [1:0] | 0 | Current sample position within the current group. | Cleared by reset, by accepted `start`, and by the accepted `GROUP_INIT` to `PREDICT` gate; incremented at `PREDICT` when the group is not terminated; holds otherwise. |

- **Register Map Base Address**: No direct bus interface. All storage is internal and observable only through the module ports.
- **Configuration Flow**: Reset sets the four registered outputs to their default values. At runtime, `cfg` is read combinationally by the width expression and by the `slice_height` and `vbr_enable` comparisons; there is no configuration shadow register or load handshake. A change to `cfg` affects the next comparison that reads it. The module does not validate, clamp, or latch any configuration field.

### Reset and Error Handling

- **Reset Behavior**: `rst_n` is active-low and synchronous. A rising edge with `rst_n` low sets `phase` = `IDLE`, `group_base` = 0, `row` = 0, and `sample_index` = 0, regardless of `fault` and all other inputs. Outputs hold their values when `rst_n` changes between rising edges. After reset release, the first sequence starts from `IDLE`.
- **Error Reporting**: The only error indication is the public `phase` value `FAULT`. The module has no fault output, fault code, interrupt, timeout flag, or error status register. A high `fault` input forces `phase` = `FAULT`; an unassigned phase value is also replaced by `FAULT`.
- **Self-Recovery Strategy**: There is no autonomous recovery, retry, replay, or drain triggered by fault. `FAULT` is absorbing until reset. The normal end-of-slice path uses the external `mux_drained`, `drain_complete`, and `output_drained` levels to advance through flush, optional VBR drain, finalize, and output drain; if any level never asserts, the phase holds indefinitely because no timeout exists.

### Parameterization and Configurable Features

- **Module Parameters**: None. The module declares no parameters and no local parameters; all widths are fixed at 16 bits for `group_base` and `row`, 2 bits for `sample_index`, and 5 bits for `phase`.

- **Runtime Configuration**: `cfg` is a packed `dsce_types_pkg::cfg_t`. The fields that affect observable behavior are `cfg.slice_width` and the native-mode flags `cfg.native_422` and `cfg.native_420` (jointly determining the derived width), `cfg.slice_height` (the row-end comparison at `NEXT_LINE`), and `cfg.vbr_enable` (the `FLUSH_WAIT` branch selection). All other fields, including `cfg.simple_422`, are accepted at the port and do not affect this module's outputs. There are no configuration registers, no MMIO addresses, and no runtime write protocol.

- **Compile Macros/Generation Options**: None. There are no `define` macros, `ifdef`/`ifndef` conditions, generate blocks, or parameter overrides in the module.

## Verification Requirements and Coverage Suggestions

- **Functional Coverage Points**:
  - Accepted start from `IDLE` with nonzero pre-existing position values, and ignored start in each non-`IDLE` reachable phase.
  - `LOAD` wait with `line_full` low and accepted move with `line_full` high.
  - All four `GROUP_INIT` gate combinations: `row` zero or nonzero crossed with `prediction_valid` low or high.
  - `PREDICT` increment, termination at `sample_index` = 2, and termination at the derived-width boundary.
  - `RATE` advance when `group_base + 3 < width`, row end when `group_base + 3 > width`, and the equality boundary `group_base + 3 == width`.
  - `VLC_UNIT` wait and accept, `FLUSH_WAIT` wait, VBR and non-VBR branches, `VBR_DRAIN` wait and completion, and `OUTPUT_DATA` wait and completion.
  - Derived width with both native flags zero, `native_422` alone, `native_420` alone, and both flags set; `simple_422` and other unused fields toggled with no output change.
  - Fault assertion in an active phase and in a wait phase, fault persistence with all normal inputs driven, unassigned phase replacement, and reset priority over fault.
  - Row increment versus last-row end, including `cfg.slice_height` equal to 1 and to a value greater than 1.
  - Post-`COMPLETE` return to `IDLE` with position outputs retained.

- **Constraints and Assumptions**:
  - `clk` is the only clock. All inputs are treated as synchronous to `clk` and are sampled only on rising edges; the testbench must hold each input stable across the intended sampling edge.
  - `cfg.slice_width` and `cfg.slice_height` are chosen to produce a positive derived width and a representable row count; the DUT does not validate configuration.
  - At most one slice sequence is outstanding. `start` is not asserted to request a new slice until the current sequence has returned to `IDLE`; a `start` asserted during `COMPLETE` is not accepted until the following `IDLE` edge.
  - Handshake levels may be held for an unbounded number of clocks; no timeout behavior is expected.
  - No data payload, tag, credit, or acknowledgement is associated with any handshake, so the testbench observes only the public phase and position outputs.

- **Test Interfaces**:
  - Driver interface: drives `clk`, `rst_n`, `start`, `cfg`, `line_full`, `prediction_valid`, `mux_push_ready`, `mux_drained`, `drain_complete`, `output_drained`, and `fault` aligned to rising edges.
  - Monitor interface: samples `phase`, `group_base`, `row`, and `sample_index` at every rising edge and records them with the sampled inputs.
  - Reference-model interface: consumes the monitor's sampled input history and predicts the next public output values for comparison.
  - Assertion interface: checks one-edge output update, phase and position hold during waits, `FAULT` stickiness, reset values and reset priority, and the strictly-less-than boundary at `RATE`.
