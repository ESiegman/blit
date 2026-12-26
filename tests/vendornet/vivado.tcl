# Stands in for Vivado's own commands that blit_netlist asks (vendornet.cpp,
# vendor_vivado_tcl), as UG835 describes them: meter.v's netlist, which is
# vivado.edf here, and its cells' places in the sources (vivado.places).
#     tclsh vivado.tcl blit_netlist.tcl OUT.edf
set ::kept [file dirname [file normalize [info script]]]
set ::rtl [expr {[info exists ::env(NETLIST_RTL)] ? $::env(NETLIST_RTL) : "/work"}]
set ::cells {}
set f [open $::kept/vivado.places]
gets $f
while {[gets $f line] >= 0} {
    lassign [split $line \t] cell file at
    lappend ::cells $cell
    set ::props($cell,FILE_NAME) [string map [list /work $::rtl] $file]
    set ::props($cell,LINE_NUMBER) $at
}
close $f
lappend ::cells clk_IBUF_inst
array set ::props {clk_IBUF_inst,FILE_NAME {} clk_IBUF_inst,LINE_NUMBER {}}
proc version {args} { return 2018.3 }
proc current_design {} { return [expr {[info exists ::empty] ? "netlist_EMPTY" : [info exists ::closed] ? "" : "impl_1"}] }
# (A part's own, with no sources: a design with nothing in it.)
proc link_design {args} { set ::empty 1 }
proc open_checkpoint {file} { if {![file exists $file]} { error "no $file" }; unset -nocomplain ::closed ::empty }
proc close_design {} { set ::closed 1; unset -nocomplain ::empty }
proc get_cells {args} { return [expr {[info exists ::empty] ? "" : $::cells}] }
# One object's property, or a list of each one's.
proc get_property {args} {
    lassign [lrange $args end-1 end] name of
    if {[llength $of] == 1} { return $::props([lindex $of 0],$name) }
    return [lmap cell $of { set ::props($cell,$name) }]
}
proc write_edif {args} { file copy -force $::kept/vivado.edf [lindex $args end] }
if {[info exists argv] && [llength $argv] == 2} {
    source [lindex $argv 0]
    puts [blit_netlist [lindex $argv 1]]
}
