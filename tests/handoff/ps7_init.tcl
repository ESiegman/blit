# (The form of Vivado's ps7_init.tcl, cut to a few writes of each step.)
proc ps7_pll_init_data_3_0 {} {
    mwr -force 0XF8000008 0x0000DF0D
    mask_write 0XF8000110 0x003FFFF0 0x000FA220
    mask_write 0XF8000100 0x0007F000 0x00028000
    mask_poll 0XF800010C 0x00000001
    mwr -force 0XF8000004 0x0000767B
}
proc ps7_clock_init_data_3_0 {} {
    mwr -force 0XF8000008 0x0000DF0D
    mask_write 0XF8000128 0x03F03F01 0x00700F01
    mwr -force 0XF8000004 0x0000767B
}
proc ps7_ddr_init_data_3_0 {} {
    mask_write 0XF8006000 0x0001FFFF 0x00000080
    mask_poll 0XF8000B74 0x00002000
    mask_poll 0XF8006054 0x00000007
}
proc ps7_mio_init_data_3_0 {} {
    mwr -force 0XF8000008 0x0000DF0D
    mask_write 0XF8000738 0x00003FFF 0x000016E1
    mask_write 0XF800073C 0x00003FFF 0x000016E0
    mwr -force 0XF8000004 0x0000767B
}
proc ps7_peripherals_init_data_3_0 {} {
    mask_write 0XE0000034 0x000000FF 0x00000006
    mask_delay 0XF8F00200 1
}
proc ps7_post_config_3_0 {} {
    mwr -force 0XF8000008 0x0000DF0D
    mask_write 0XF8000900 0x0000000F 0x0000000F
    mask_write 0XF8000240 0xFFFFFFFF 0x00000000
    mwr -force 0XF8000004 0x0000767B
}
proc ps7_mio_init_data_1_0 {} {
    mask_write 0XF8000738 0x00003FFF 0x000016E1
}

set APU_FREQ 666666666

proc mask_poll { addr mask } {
    set count 1
    set curval "0x[string range [mrd $addr] end-8 end]"
    set maskedval [expr {$curval & $mask}]
    while { $maskedval == 0 } {
        set curval "0x[string range [mrd $addr] end-8 end]"
        set maskedval [expr {$curval & $mask}]
        set count [ expr { $count + 1 } ]
        if { $count == 100000000 } {
            puts "Timeout Reached. Mask poll failed at ADDRESS: $addr MASK: $mask"
            break
        }
    }
}
proc ps_version { } {
    set si_ver "0x[string range [mrd 0xF8007080] end-8 end]"
    set mask_sil_ver "0x[expr {$si_ver >> 28}]"
    return $mask_sil_ver;
}
proc ps7_post_config {} {
    set PCW_SILICON_VER_1_0 "0x0"
    set sil_ver [ps_version]
    if { $sil_ver == $PCW_SILICON_VER_1_0} {
        ps7_post_config_1_0
    } else {
        ps7_post_config_3_0
    }
}
proc ps7_init {} {
    ps7_mio_init_data_3_0
    ps7_pll_init_data_3_0
    ps7_clock_init_data_3_0
    ps7_ddr_init_data_3_0
    ps7_peripherals_init_data_3_0
}
