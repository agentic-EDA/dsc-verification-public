set top $::env(TOP)
set dir $::env(OUT)
set target $::env(PERIOD_PS)
foreach t {SIMPLE INVBUF AO OA SEQ} {
    read_liberty [lindex [glob lib/*_${t}_*.lib] 0]
}
report_units
if {$top eq "dsce_frame_top"} {
    read_verilog fixed/dsce_top/mapped.v
    read_verilog $dir/wrapper.v
} else {
    read_verilog $dir/mapped.v
}
if {$top eq "dsce_top" || $top eq "dsce_frame_top"} {
    link_design -no_black_boxes $top
} else {
    link_design $top
}
puts "LINK_COMPLETE"
flush stdout
set clkport [get_ports -quiet clk]
if {[llength $clkport]} {
    create_clock -name core_clk -period $target $clkport
    set inputs [delete_from_list [all_inputs] $clkport]
} else {
    if { $top ne "dsce_pred_quant_recon" } { error "missing clock $top" }
    create_clock -name core_clk -period $target
    set inputs [all_inputs]
}
set_input_delay 0 -clock core_clk $inputs
set_output_delay 0 -clock core_clk [all_outputs]
report_clock_properties
puts "CONSTRAINT_CHECK [check_setup]"
foreach mode {max min} {
    puts "TIMING $mode"
    report_worst_slack -$mode -digits 5
    report_tns -$mode -digits 5
    puts "NEGATIVE_ENDPOINTS $mode [sta::endpoint_violation_count $mode]"
    flush stdout
    report_checks -path_delay $mode -group_path_count 3 -endpoint_path_count 1 -digits 4 -format full -fields {fanout capacitance slew input_pin net} -no_line_splits > $dir/paths_$mode.rpt
    report_checks -path_delay $mode -group_path_count 10 -endpoint_path_count 1 -digits 4 -format summary -no_line_splits
    report_checks -path_delay $mode -group_path_count 100 -endpoint_path_count 1 -digits 4 -format summary -slack_max 0 -no_line_splits > $dir/violations_$mode.rpt
}
if {[llength $clkport]} {
    puts "REGISTERS [llength [all_registers]]"
    puts "REG_TO_REG"
    if {$top eq "dsce_frame_top"} {
       # The frame is large. Reuse the global reports, accept reg->reg only when both ends really are DFFs.
       puts "CHECK_MAX_PATH_PINS"
    } else {
    report_checks -from [all_registers -output_pins] -to [all_registers -data_pins] -path_delay max -digits 4 -format summary -group_path_count 5 -no_line_splits
    }
}
puts "STA_ENDPOINTS [sta::endpoint_count]"
puts "TIMING_COMPLETE"
flush stdout
set_power_activity -input -activity 0.5 -duty 0.5
set qpins [all_registers -output_pins]
puts "FIXED_Q_ACTIVITY [llength $qpins] 0.5"
if {[llength $qpins]} {
   set_power_activity -pins $qpins -activity 0.5 -duty 0.5
}
flush stdout
report_power -digits 6
puts "POWER_COMPLETE"
exit
