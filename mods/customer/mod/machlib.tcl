# machlib.tcl - the printer's saved machine settings file (step 8.24), shared by sgwebd.tcl and machguard.tcl.
# /media/mmcblk0p1/machine_param_ref.bin = header (00 01, 0x80|k, k-1 x ff, one length byte = file size - 9 mod 256: 23 bytes in the older files,
# 22 in the file the app saved on, so its length is found, not assumed) + JSON text ('{' .. '}') + 00 02 02 +
# CRC-16/KERMIT of the JSON text (poly 0x1021 reflected = 0x8408, init 0, no final xor), low byte first.
# Verified on 3 files of 2 different contents. Runs under the stock jimsh (Jim Tcl 0.80).
# Binary bytes are never put through a Tcl string: header and trailer are written with dd / printf.

# name {lo hi}: the settings the dashboard may change (same table as libsgtap sgmach.c and the page)
set mach_keys {
    i_hold {0 31}  i_run {0 31}  i_change_interval {1 31}  i_change_time {100 10000}
    z_i_hold {0 31}  z_i_run {0 31}  sg_leveing_ths {0 100000}  sg_foregin_triger_ths {0 100000}
    before_n_layer_x_time_slow_mode {0 60000}  after_n_layer_x_time_slow_mode {0 60000}
    before_n_layer_x_time_fast_mode {0 60000}  after_n_layer_x_time_fast_mode {0 60000}
}
set MACH_HDR 23                           ;# only the fallback; the real length = the offset of the first '{' (mach_hdrlen)
set MACH_TRL 5

# header length of a machine settings file: the offset of the first '{' within its first 48 bytes (the header has none); 23 if not found
proc mach_hdrlen {path} {
    global MACH_HDR
    set i 0
    foreach x [split [exec od -An -tu1 -N48 $path]] {
        if {$x eq ""} continue
        if {$x == 123} { return $i }
        incr i
    }
    return $MACH_HDR
}

proc crc16k {s} {
    global crc16tab
    if {![info exists crc16tab]} {
        for {set n 0} {$n < 256} {incr n} {
            set c $n
            for {set i 0} {$i < 8} {incr i} {
                set c [expr {($c & 1) ? (($c >> 1) ^ 0x8408) : ($c >> 1)}]
            }
            lappend crc16tab $c
        }
    }
    set crc 0
    foreach ch [split $s ""] {
        scan $ch %c b
        set crc [expr {($crc >> 8) ^ [lindex $crc16tab [expr {($crc ^ $b) & 255}]]}]
    }
    return $crc
}

# -> {ok json crc_in_file}: ok 1 when header/trailer shape and the CRC are right
proc mach_read {path} {
    global MACH_TRL
    if {![file exists $path]} { return {0 {} 0} }
    set sz [file size $path]
    if {$sz < 60 || $sz > 65536} { return {0 {} 0} }
    set hdr [mach_hdrlen $path]
    if {$hdr < 10 || $hdr > 40 || $sz < $hdr + $MACH_TRL + 20} { return {0 {} 0} }
    set n [expr {$sz - $hdr - $MACH_TRL}]
    set f [open $path r]
    $f seek $hdr
    set json [$f read $n]
    $f close
    if {[string length $json] != $n || [string index $json 0] ne "\{" || [string index $json end] ne "\}"} {
        return [list 0 {} 0]
    }
    set t [exec od -An -tu1 -j [expr {$sz - $MACH_TRL}] $path]
    set t [split [string trim $t]]
    set tr {}
    foreach x $t { if {$x ne ""} { lappend tr $x } }
    if {[llength $tr] != 5 || [lrange $tr 0 2] ne {0 2 2}} { return [list 0 $json 0] }
    set crc [expr {[lindex $tr 3] + 256 * [lindex $tr 4]}]
    return [list [expr {[crc16k $json] == $crc}] $json $crc]
}

# write header (copied from src) + json + trailer to dst
proc mach_write {src json dst} {
    set crc [crc16k $json]
    exec dd if=$src of=$dst bs=[mach_hdrlen $src] count=1 2>/dev/null
    set f [open $dst a]
    $f puts -nonewline $json
    $f close
    exec printf [format {\000\002\002\%03o\%03o} [expr {$crc & 255}] [expr {$crc >> 8}]] >> $dst
}

# apply {name value ...} to the JSON text; error if a name is not exactly once in it
proc mach_patch {json pairs} {
    foreach {k v} $pairs {
        set pat "\"$k\":(-?\[0-9\]+(\\.\[0-9\]+)?)"
        if {[regexp -all $pat $json] != 1} { error "setting $k not found in the saved file" }
        regsub $pat $json "\"$k\":$v" json
    }
    return $json
}

# ---- any setting of the file by its page name (POST /api/machine/set) ----
# spec = name | ax0.name | ax1.name | rp.name, each optionally [i]: ax0/ax1 = element 0/1 of "axis_params", rp = "rotate_param"
# (its first element when it is an array); a plain name must be in the file exactly once. Only number / true / false values.
proc mach_ws {c} { expr {$c ne "" && [string first $c " \t\r\n"] >= 0} }

# index after the string that starts (with its quote) at i
proc mach_skipstr {json i} {
    set n [string length $json]
    incr i
    while {$i < $n} {
        set ch [string index $json $i]
        if {$ch eq "\\"} { incr i 2; continue }
        if {$ch eq "\""} { return [expr {$i + 1}] }
        incr i
    }
    return $n
}

# index after the JSON value that starts at i
proc mach_valend {json i} {
    set n [string length $json]
    set ch [string index $json $i]
    if {$ch eq "\""} { return [mach_skipstr $json $i] }
    if {$ch eq "\{" || $ch eq "\["} {
        set d 0
        while {$i < $n} {
            set ch [string index $json $i]
            if {$ch eq "\""} { set i [mach_skipstr $json $i]; continue }
            if {$ch eq "\{" || $ch eq "\["} {
                incr d
            } elseif {$ch eq "\}" || $ch eq "\]"} {
                incr d -1
                if {$d == 0} { return [expr {$i + 1}] }
            }
            incr i
        }
        return $n
    }
    while {$i < $n && [string first [string index $json $i] ",\}\] \t\r\n"] < 0} { incr i }
    return $i
}

# {start end} of element k of the array whose '[' is at p
proc mach_elem {json p k} {
    if {[string index $json $p] ne "\["} { error "not an array" }
    set i [expr {$p + 1}]
    for {set j 0} {$j <= $k} {incr j} {
        while {[mach_ws [string index $json $i]]} { incr i }
        if {[string index $json $i] eq "\]" || $i >= [string length $json]} { error "element $k not in the saved file" }
        set e [mach_valend $json $i]
        if {$j == $k} { return [list $i $e] }
        set i $e
        while {[mach_ws [string index $json $i]]} { incr i }
        if {[string index $json $i] eq ","} { incr i }
    }
}

# start of the value of "k": between s and e; error unless exactly one
proc mach_keyval {json k s e} {
    set hits {}
    set pat "\"$k\""
    set i $s
    while {[set i [string first $pat $json $i]] >= 0 && $i < $e} {
        set j [expr {$i + [string length $pat]}]
        while {[mach_ws [string index $json $j]]} { incr j }
        if {[string index $json $j] eq ":"} {
            incr j
            while {[mach_ws [string index $json $j]]} { incr j }
            lappend hits $j
        }
        set i $j
    }
    if {[llength $hits] != 1} { error "setting $k is not exactly once in the saved file" }
    return [lindex $hits 0]
}

# whole-number settings (the app's settings table, V1.5.7B = V1.5.9: type int); every other number may have decimals
set mach_ints {
    after_n_layer_x_time_fast_mode after_n_layer_x_time_slow_mode aic_enable aic_tlp_interval_layers
    aic_tlp_snapshot_int aic_tlp_snapshot_time aic_tlp_switch beep_frequency beep_volume
    before_n_layer_x_time_fast_mode before_n_layer_x_time_slow_mode complete_ctrl_mode endstop_mode feed_in_speed
    feed_out_speed first_starting first_use_test home_direction i_change_interval i_change_time i_hold i_run
    indicate_light_pwm indicate_light_pwm_frequency layer_n_value lock_screen_time mainboard_fan_ctrl_mode
    mainboard_fan_pwm mainboard_fan_pwm_frequency motor_sync_mode pausing_ctrl_mode print_estimate_reserved_time
    print_file_check printing_level_mode probe_resin_flag sg_calibrate_cool_time
    sg_calibrate_disturbance_threshold sg_calibrate_max_cool_time sg_foregin_release_ths sg_foregin_triger_ths
    sg_leveing_ths sg_level_zero sg_release_max_count sg_release_ths sg_resin_probe_c_enable
    sg_resin_probe_c_max_ths sg_resin_probe_c_min_ths sg_resin_probe_c_time sg_resin_probe_ths sg_resin_zero
    sg_zero standby_gray_time standby_time stepper_direction stoping_ctrl_mode tank_heat_mode_xz
    tank_heat_once_time_limit tank_heat_temperature_range tank_heat_temperature_range2 tank_heat_wait_time
    tank_heat_x_gap_time tank_heat_x_position tank_heat_x_speed tank_heat_z_gap_time tank_heat_z_position_max
    tank_heat_z_position_min tank_heat_z_speed tank_pre_heat_max_time tank_pre_heat_temperature_target
    tank_temperature_detection_state tank_temperature_max_limit tank_temperature_mod_10_20
    tank_temperature_mod_1_10 tank_temperature_mod_20_ tank_temperature_target temp_factory_max temp_factory_min
    temp_mode temperature_detection_state temperature_max_limit uv_light_ctrl_mode uv_light_fan_ctrl_mode
    uv_light_fan_pwm uv_light_fan_pwm_frequency uv_light_pwm uv_light_pwm_frequency x_home_move_to_zero
    z_home_move_to_zero z_i_hold z_i_run zero_mode endstop_polarity
}

# -> {json old}: the value of spec set to v (a number; 0 / 1 for true / false; a whole number where the file has one)
proc mach_patch_path {json spec v} {
    if {![regexp {^((ax[01]|rp)\.)?([a-z][a-z0-9_]*)(\[([0-9])\])?$} $spec -> g1 grp k i1 idx]} { error "bad setting name $spec" }
    if {![regexp {^-?[0-9]+(\.[0-9]+)?$} $v] || abs($v) > 1e7} { error "$spec: bad value" }
    set s 0
    set e [string length $json]
    if {$grp ne ""} {
        set p [mach_keyval $json [expr {$grp eq "rp" ? "rotate_param" : "axis_params"}] 0 $e]
        if {$grp eq "rp" && [string index $json $p] eq "\{"} {
            set se [list $p [mach_valend $json $p]]
        } else {
            set se [mach_elem $json $p [expr {$grp eq "ax1" ? 1 : 0}]]
        }
        lassign $se s e
        if {[string index $json $s] ne "\{"} { error "$spec: unexpected layout" }
    }
    set a [mach_keyval $json $k $s $e]
    if {$idx ne ""} {
        lassign [mach_elem $json $a $idx] a b
    } else {
        set b [mach_valend $json $a]
    }
    set old [string range $json $a [expr {$b - 1}]]
    if {$old eq "true" || $old eq "false"} {
        if {$v ne "0" && $v ne "1"} { error "$spec: 0 or 1" }
        set new [expr {$v ? "true" : "false"}]
    } elseif {[regexp {^-?[0-9]+(\.[0-9]*)?([eE][-+]?[0-9]+)?$} $old]} {
        if {$k in $::mach_ints && ![regexp {^-?[0-9]+$} $v]} { error "$spec: a whole number" }
        set new $v
    } else {
        error "$spec is not a number in the saved file"
    }
    return [list "[string range $json 0 [expr {$a - 1}]]$new[string range $json $b end]" $old]
}

# settings that need the printer password (axis mechanics, motor currents, safety limits, sensor zeros, first-start flags)
proc mach_critical {spec} {
    expr {[regexp {^(ax[01]|rp)\.} $spec] || [regexp {^(acceleration|deceleration|temperature_max_limit|tank_temperature_max_limit|temp_factory_max|temp_factory_min|temperature_detection_state|tank_temperature_detection_state|sg_zero|sg_resin_zero|sg_level_zero|manual_x_max_zero|first_starting|first_use_test|print_file_check|sg_calibrate_[a-z_]+|sg_release_ths|sg_release_max_count|sg_foregin_triger_ths|sg_foregin_release_ths)$} $spec]}
}
