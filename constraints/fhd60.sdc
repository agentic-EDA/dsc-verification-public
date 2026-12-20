# Design target only. No target library/device or implemented STA is implied.
create_clock -name core_clk -period 4.000 [get_ports clk]
# Integrators must supply platform-specific IO delays, clock uncertainty,
# reset constraints, memory timing models and analysis corners.
