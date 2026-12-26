# Stands in for Vivado's own commands that blit_floorplan asks (floorplan.cpp,
# floorplan_vivado_tcl), as UG835 and UG912 describe them: a corner of an
# Artix-7 with blinky.v placed in it. artix.floorplan is what comes of it:
#     tclsh vivado.tcl blit_floorplan.tcl artix.floorplan
array set ::tiles {}
set ::tile_list {}
# A tile: its type, its place in the grid, and its sites.
proc tile {type name x y args} {
    lappend ::tile_list $name
    set ::tiles($name) $args
    set ::props($name,TYPE) $type
    set ::props($name,GRID_POINT_X) $x
    set ::props($name,GRID_POINT_Y) $y
}
# Ten rows, a clock's row in their middle; y counts down the chip.
for {set row 0} {$row < 10} {incr row} {
    set y [expr {9 - $row + ($row < 5)}]
    if {$row % 2 == 0} { tile LIOB33 LIOB33_X0Y$row 0 [expr {$y}] IOB_X0Y[expr {$row + 1}] IOB_X0Y$row }
    tile VBRK VBRK_X1Y$row 1 $y
    tile CLBLL_L CLBLL_L_X2Y$row 2 $y SLICE_X0Y$row SLICE_X1Y$row
    tile INT_L INT_L_X2Y$row 3 $y
    tile INT_R INT_R_X3Y$row 4 $y
    tile CLBLM_R CLBLM_R_X3Y$row 5 $y SLICE_X2Y$row SLICE_X3Y$row
    if {$row % 5 == 0} {
        set n [expr {$row / 5}]
        tile BRAM_L BRAM_L_X6Y$row 6 $y RAMB18_X0Y[expr {2 * $n}] RAMB18_X0Y[expr {2 * $n + 1}] RAMB36_X0Y$n
    }
    tile BRAM_INT_INTERFACE_L BRAM_INT_INTERFACE_L_X6Y$row 7 $y
    tile INT_L INT_L_X6Y$row 8 $y
    if {$row == 4} { foreach x {2 3 4 5 8} { tile HCLK_CLB HCLK_CLB_X${x}Y5 $x 5 } }
}
# A module: its cells below. A cell: its place, and its line in the sources.
proc module {name type} { lappend ::modules $name; set ::props($name,REF_NAME) $type }
proc cell {name type site bel {line ""}} {
    lappend ::cells $name
    foreach {k v} [list REF_NAME $type LOC $site BEL $bel LINE_NUMBER $line FILE_NAME [expr {$line eq "" ? "" : "$::here/blinky.v"}]] { set ::props($name,$k) $v }
}
set ::here [expr {[info exists ::env(FLOORPLAN_RTL)] ? $::env(FLOORPLAN_RTL) : "/work"}]
module u_count counter
module u_edge edges
foreach {bit bel} {0 AFF 1 BFF 2 CFF 3 DFF} { cell u_count/n_reg\[$bit\] FDRE SLICE_X0Y3 SLICEL.$bel 18 }
cell {u_count/n[1]_i_1} LUT2 SLICE_X0Y3 SLICEL.B6LUT 18
cell {u_count/n[2]_i_1} LUT3 SLICE_X0Y3 SLICEL.C6LUT 18
cell {u_count/n[3]_i_1} LUT4 SLICE_X0Y3 SLICEL.D6LUT 18
cell u_edge/last_reg FDRE SLICE_X2Y6 SLICEM.AFF 28
cell u_edge/rose_reg FDRE SLICE_X2Y6 SLICEM.BFF 29
cell u_edge/rose_i_1 LUT2 SLICE_X2Y6 SLICEM.B6LUT 29
cell clk_IBUF_inst IBUF IOB_X0Y1 IOB33.INBUF_EN
cell led_OBUF_inst OBUF IOB_X0Y4 IOB33.OUTBUF
cell tick_OBUF_inst OBUF IOB_X0Y7 IOB33.OUTBUF
cell GND GND "" ""
# The routing: each net's pips, a tile's all from one table of its wires.
set ::pips {
    {u_count/n[3]} {INT_L_X2Y3/INT_L.LOGIC_OUTS_L3->>EE2BEG0 INT_L_X2Y3/INT_L.LOGIC_OUTS_L3->>WW2BEG1 INT_R_X3Y3/INT_R.EE2END0->>NN2BEG0 INT_R_X3Y5/INT_R.NN2END0->>NR1BEG0 INT_R_X3Y6/INT_R.NR1END0->>IMUX3 INT_L_X2Y3/INT_L.LOGIC_OUTS_L3->>IMUX_L8}
    {u_count/n[2]} {INT_L_X2Y3/INT_L.LOGIC_OUTS_L2->>NR1BEG2 INT_L_X2Y4/INT_L.NR1END2->>SR1BEG2 INT_L_X2Y3/INT_L.SR1END2->>IMUX_L20}
    tick_OBUF {INT_R_X3Y6/INT_R.LOGIC_OUTS1->>NW2BEG1 INT_L_X2Y7/INT_L.NW2END1->>WL1BEG0 INT_L_X2Y7/INT_L.WL1END0<<->>LV_L0}
}
proc version {args} { return 2024.2 }
proc current_design {} { return [expr {[info exists ::empty] ? "netlist_EMPTY" : [info exists ::closed] ? "" : "impl_1"}] }
# (A part's own, with no sources: a design with nothing in it.)
proc link_design {args} { set ::empty 1 }
proc open_checkpoint {file} { if {![file exists $file]} { error "no $file" }; unset -nocomplain ::closed ::empty }
proc close_design {} { set ::closed 1; unset -nocomplain ::empty }
set ::props(impl_1,PART) xc7a35tcpg236-1
set ::props(impl_1,TOP) blinky
proc get_property {args} {
    lassign [lrange $args end-1 end] name of
    if {![info exists ::props($of,$name)]} { error "ERROR: \[Common 17-161\] no property $name on $of" }
    return $::props($of,$name)
}
proc get_tiles {args} { return $::tile_list }
proc get_sites {args} { return $::tiles([lindex $args end]) }
proc get_cells {args} { return [expr {[info exists ::empty] ? "" : [lindex $args end] eq "!IS_PRIMITIVE" ? $::modules : $::cells}] }
proc get_nets {args} { return [dict keys $::pips] }
proc get_pips {args} {
    set of [lindex $args end]
    if {[dict exists $::pips $of]} { return [dict get $::pips $of] }
    # A tile's: what it can start, twelve ways out of it (a real one has 102).
    set out {}
    foreach wire {EE2BEG0 EE2BEG1 WW2BEG1 WL1BEG0 NN2BEG0 NR1BEG0 NR1BEG2 NW2BEG1 SR1BEG2 SS2BEG3 LV_L0 LH0 IMUX3 CTRL0} {
        lappend out $of/$::props($of,TYPE).SE2END0->>$wire $of/$::props($of,TYPE).LOGIC_OUTS0->>$wire
    }
    return $out
}
if {[info exists argv] && [llength $argv] == 2} {
    source [lindex $argv 0]
    puts [blit_floorplan [lindex $argv 1]]
}
