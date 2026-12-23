# Run by xsdb (AMD's debugger, with Vitis or the free Lab Edition): the
# design into the FPGA, and a Zynq's processor system set up as the design
# has it. The program is loaded by the debugger after it. blit writes this
# from the hardware handoff. A board on another machine: HW_SERVER_URL=tcp:HOST:3121.
set here [file dirname [file normalize [info script]]]

if {[catch {
    if {[info exists ::env(HW_SERVER_URL)]} { connect -url $::env(HW_SERVER_URL) } else { connect }

    proc pick {filter} { targets -set -nocase -filter $filter }
    set zynq   [file exists $here/ps7_init.tcl]
    set zynqmp [file exists $here/psu_init.tcl]

    if {$zynq || $zynqmp} {
        puts "Resetting the processor system"
        pick {name =~ "APU*"}
        rst -system
        after 3000
    }
    set bits [glob -nocomplain $here/design.*]
    if {[llength $bits]} {
        puts "Programming the FPGA with [lindex $bits 0]"
        pick {name =~ "xc*" || name == "PL"}
        fpga -file [lindex $bits 0]
    }
    if {$zynq} {
        puts "Setting the processor system up"
        pick {name =~ "APU*"}
        configparams force-mem-access 1
        source $here/ps7_init.tcl
        ps7_init
        ps7_post_config
        configparams force-mem-access 0
        pick {name =~ "*Cortex-A9*#0"}
        stop
    } elseif {$zynqmp} {
        puts "Setting the processor system up"
        pick {name =~ "APU*"}
        configparams force-mem-access 1
        source $here/psu_init.tcl
        psu_init
        after 1000
        psu_ps_pl_isolation_removal
        after 1000
        psu_ps_pl_reset_config
        catch {psu_protection}
        configparams force-mem-access 0
        pick {name =~ "*Cortex-A53*#0"}
        rst -processor -clear-registers
    } else {
        pick {name =~ "*MicroBlaze*#0" || name =~ "Hart*#0"}
        rst -processor
    }
    puts "Ready"
    disconnect
} why]} {
    puts stderr "ERROR: $why"
    exit 1
}
exit
