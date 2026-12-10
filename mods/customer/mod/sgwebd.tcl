# sgwebd.tcl - write helper for the dashboard hosted on the printer (step 8.6).
# Runs under the stock jimsh (Jim Tcl 0.80), started by hook.sh. Ports 80 (so that
# http://<printer>/ opens the dashboard) and 8080 (the page's API calls).
# The page itself, the printer API (SDCP websocket), files and the live force feed
# (/tmp/sgweb/live.json, written by libsgtap) all come from the app's own web server on
# port 3030, which is read only. This helper only takes the few writes:
#   GET  /                 -> redirect to the page on :3030
#   POST /api/cmd          body "tare" | "untare" | "auto 0|1" | "k <counts/g>" |
#                          "heat P TPRE H TPRINT [Z]" (pre-heat 0|1, C, heating during print 0|1, C, Z 0|1 = move the plate with the pre-heat) |
#                          "waitmin2 MIN2 N [GRAD2 [WIN2 [NG]]]" (second minimum wait, >= 1 s, from layer N to the end; N 0 = off; second set change / window from layer NG) | "wait DW WH GRAD WIN MIN [DB [WT]]" (dynamic wait 0|1, Wait & heat 0|1,
#                          g/s 0.2-5, s 0.6-3, s >= 1, dynamic wait on bottom layers 0|1,
#                          tare in the wait 0|1) | "settings save|restore|defaults" |
#                          "tilt N A B C D E F S P R T X Y" (N 0-999, speeds 10-144 even, stage
#                          angles E F X Y 0 or 10-120 even) | "tilt stock" |
#                          "slowset A B C D E F" (slow layer set: speeds 10-144 even, angles E F
#                          0 or 10-120 even) | "slowbeep 0|1|test" (dev: beep 2 layers before a slow range; test beep) | "mx on" | "mx off" | "mx set T1 T2 T3 T4 MIRX MIRY" (Multi Exposure, AA variant: quadrant times in s >= 0.1, mirror flags) | "expo off" | "expo B N" (exposure time of the bottom / normal layers in ms 0-60000, "-" = the file's value; allowed without a job: the times wait for the next job) | "waitov 0|1" (ignore the slicer wait after retract while the dynamic wait is on) | "gsync ON AUTO OFFSET_MS" | "gsync search" (release synced to the gauge poll clock) | "slowlayers 0|1" (slow layer lists on/off) | "tilt2 0|1" (two-stage fix) | "joblog 0|1" (CSV per print) | "uisleep IDLE PRINT" (UI loop sleep, ms 5-500)
#                          -> /tmp/sgweb/cmd.<id> for libsgtap (result in live.json "cmd")
#   POST /api/slow         body "<print file name without extension>\n<layer list>": checks the
#                          list (layers 1-based, "20-35" / "120", separated by commas, spaces
#                          or lines, "#" comments; same rules as libsgtap sgtilt.c) and writes
#                          sglog/layertilt/<name>.txt -> {"ok":true,"nl":layers,"nr":ranges}
#   POST /api/slowdel      body "<name>": deletes that list
#   POST /api/fprof        body "<print file name without extension>\n<profile name>" (empty = none): sglog/fileprofile/<name>.txt
#   POST /api/flex         body "on" | "off": backup of the machine settings file (sglog/machine_backups), then the library command "flex on|off" (Flex Plate card)
#   POST /api/profdel      body "<profile name>": deletes sglog/profiles/<name>.txt and the file links to it
#   POST /api/tiltprof     body "<name>\n<lines>": a tilt speed profile -> sglog/tiltprofiles/<name>.txt; lines "n N" (the fast
#                          stage starts after layer N, 0-999) and "slow|fast release|return FIRST ANGLE THEN" once each (speeds
#                          10-144 even; the move starts with FIRST and goes on with THEN from ANGLE, 10-120 even; ANGLE 0 = one
#                          speed: the release then uses THEN, the return FIRST; Dynamic lift: release FIRST = start, THEN = after the peel); "#" comments. The page
#                          applies a profile with the library command "tilt ..."
#   POST /api/tiltprofdel  body "<name>": deletes that tilt profile
#   (the page reads the lists through :3030, /media/mmcblk0p2/sglog/layertilt/)
#   POST /api/machine     body "<label>\n<name value>\n..." (settings of machlib.tcl mach_keys, ints in range):
#                          backup of the saved machine settings file (last 10 in sglog/machine_backups/), the
#                          values patched into it, its CRC recomputed, written + read back -> {"ok":true,"n":..,"backup":".."}
#   POST /api/machine/set body "<label>\n<spec value>\n...[\nauth:<password>]": ANY number of the saved file (settings panel);
#                          spec = name | ax0.name | ax1.name | rp.name, optionally [i] (machlib.tcl mach_patch_path); whole numbers where
#                          the app keeps ints, the mach_keys ranges; settings of mach_critical need the password. Backup, CRC, written +
#                          read back as /api/machine -> {"ok":true,"n":..,"backup":"..","crit":0|1}. The page then sends cmd "mreload"
#                          (libsgtap: the app's own loader reads the file into the live settings).
#   POST /api/machine/restore  body "<backup file name>": the backup (CRC checked) becomes the saved file
#   POST /api/machine/delete body "<backup file name>": deletes that backup from sglog/machine_backups
#   POST /api/tldel        body "<job log name>\n...": deletes only the time-lapse of those jobs (the logs stay)
#   POST /api/logdel       body "<job log name>\n...": deletes job logs (<date>_<name>.csv / boot<n>_<name>.csv)
#   POST /api/wtdel        body "<wait test log name>\n...": deletes sglog/waittest/waittest_<h>mm_<date>_<time>.csv (not the one being written)
#                          and their .txt, never the running job's; tilt_*.csv are not touched
#   (cmd "mset NAME OLD NEW" = one live machine setting, libsgtap sgmach.c)
#   (cmd "lcdswap NAME RESET" = replace the image of a running lcdshow, RESET 0/1; cmd "lcdshow NAME UV SECS" / "lcdoff": show a stream image on the exposure LCD with the UV off (UV 0) or up to 100 %,
#    fan 100 % on all the time, 1-30 s, idle printer only, libsgtap sgdisp.c; NAME = text | grid | full | a file sglcd/<name>.bin)
#   POST /api/clock        body "YYYY-MM-DD HH:MM:SS" (the browser's wall time): sets the system clock, only while it
#                          is unset (before 2020) and the year is 2024-2039; the router sync in hook.sh still wins later
#   POST /api/calib?k=K    body = calibration details (JSON, < 8 KB): appended to
#                          sglog/calibration.log, then "k K" as above
#   GET  /api/optin        {"gaugefw":t,"terminal":t} (t = unix time it was switched on, 0 = off; sglog/optin.txt)
#   POST /api/optin        body "<feature> on\nauth:<password>" | "<feature> off": opt-in for features that may not be revertable or that open
#                          the printer wider (gaugefw = 16K strain gauge board firmware installer, terminal = the dashboard's shell)
#   GET  /api/gaugefw      {"avail","md5","state":"stock|probe|40hz|revert|unknown","images":[..],"backup","optin","idle"}
#   POST /api/gaugefw      body "INSTALL <probe|40hz|revert|stock>\nauth:<password>" (opt-in gaugefw, printer idle): the image becomes
#                          /customer/resources/upgrade_cbd_app_lcd_strain_gauge_1.1.0.bin (the original is kept once in sglog/gaugefw_backup/,
#                          "stock" puts it back); the board takes it at the next power cycle
#   GET  /api/diag?t=camera|network|system|gauge|logs|all  (login) read-only report, text/plain
#   POST /api/term         body = shell command (opt-in terminal): runs as root, no input, one at a time, stopped after 10 min;
#                          every command is appended to sglog/terminal.log
#   GET  /api/term?off=N   (login, opt-in) output from byte N, headers X-Run 0|1, X-Rc, X-Cwd, X-Off (next N); POST /api/term/kill stops it
#   GET  /api/stock/check  verify the cached stock image and that the printer is idle
#   POST /api/stock/restore body "RESTORE STOCK V1.5.9\nauth:<password>": arm eMMC update, then reboot
#   POST /api/password     body "<new password>\nauth:<current password>": changes the printer (= telnet root) password
# PASSWORD: the root password of mod/shadow (bind-mounted over /etc/shadow by hook.sh). A critical endpoint takes the
# password as the LAST line of its body, "auth:<password>" (take_auth), and answers 403 unless auth_check accepts it:
#   set pa [take_auth $body]; set m [auth_check [lindex $pa 1]]; if {$m ne ""} { return [err $c 403 $m] }
# 5 wrong passwords lock the critical endpoints for 5 minutes. The password is never logged or stored.
# LOGIN: every POST except /api/login, /api/logout and /api/clock needs the header
#   X-SG-Token: <32 hex> from POST /api/login (body = the printer password, same 5-wrong lock; answer {"ok":true,"token":..,"ttl":s});
#   missing / unknown = 401 {"error":"login required"}. Tokens live in memory only (a restart ends all logins), at most 20; a login has NO
#   time limit (it ends by log out, a restart or a password change). GET /api/session -> {"in":b,"left":s,"ttl":s}
#   (left / ttl = a huge constant), POST /api/logout (this login), POST /api/logout_all.
#   GET  /api/ping
# Answers carry Access-Control-Allow-Origin: * (the page lives on another port).
# Env (tests): SGWEBD_PORT (list), SGWEBD_LIVEDIR, SGWEBD_CSVDIR, SGWEBD_MACHFILE, SGWEBD_SHADOW, SGWEBD_ETCSHADOW.

set ports   [env SGWEBD_PORT {80 8080}]
set livedir [env SGWEBD_LIVEDIR /tmp/sgweb]
set csvdir  [env SGWEBD_CSVDIR /media/mmcblk0p2/sglog]
set page    /customer/mod/www/index.html
set mfile   [env SGWEBD_MACHFILE /media/mmcblk0p1/machine_param_ref.bin]
set mbakdir $csvdir/machine_backups
set moddir  [file dirname [info script]]
set stockscript [file join $moddir stock_restore.sh]
set cfwscript   [file join $moddir cfw_update.sh]
set cfwstage    [env SGWEBD_CFWSTAGE /tmp/cfw_stage]
set targetfile  [file join $moddir TARGET]
set stock_ver "V1.5.9"
if {[file exists $targetfile]} {
    catch {
        set tf [open $targetfile r]
        foreach line [split [read $tf] "\n"] {
            if {[string match "STOCK_VERSION=*" $line]} {
                set v [string trim [string range $line 14 end]]
                if {$v ne ""} { set stock_ver $v }
            }
        }
        close $tf
    }
}
set shadowfile [env SGWEBD_SHADOW [file join [file dirname [info script]] shadow]]
set etcshadow [env SGWEBD_ETCSHADOW /etc/shadow]
set auth_fails 0
set auth_until 0
set seq 0
set sess {}          ;# login sessions: token -> expiry (seconds of uptime)
set sess_ttl 315360000   ;# a login has no time limit: its expiry is 10 years of uptime away
set req_tok ""       ;# the X-SG-Token header of the request being handled
source [file join [file dirname [info script]] machlib.tcl]

proc log {msg} {
    puts "[clock format [clock seconds] -format {%Y-%m-%d %H:%M:%S}] $msg"
    flush stdout
}

proc reply {c code body {ctype application/json} {extra {}}} {
    set text [dict get {200 OK 204 {No Content} 302 Found 400 {Bad Request} 401 Unauthorized 403 Forbidden
                        404 {Not Found} 405 {Method Not Allowed} 409 Conflict 413 {Payload Too Large}
                        500 {Internal Server Error}} $code]
    $c puts -nonewline "HTTP/1.1 $code $text\r\nContent-Type: $ctype\r\nContent-Length: [string bytelength $body]\r\n"
    $c puts -nonewline "Access-Control-Allow-Origin: *\r\nAccess-Control-Allow-Methods: GET, POST, OPTIONS\r\n"
    $c puts -nonewline "Access-Control-Allow-Headers: Content-Type, X-SG-Token\r\nCache-Control: no-store\r\nConnection: close\r\n"
    foreach {k v} $extra { $c puts -nonewline "$k: $v\r\n" }
    $c puts -nonewline "\r\n$body"
}

proc err {c code msg} { reply $c $code "{\"error\":\"$msg\"}" }

proc json_esc {s} {
    string map {\\ \\\\ \" \\\" \n { } \r {} \t { }} $s
}

proc kv_parse {text} {
    set d {}
    foreach line [split $text "\n"] {
        set i [string first "=" $line]
        if {$i > 0} {
            dict set d [string range $line 0 $i-1] [string range $line [expr {$i + 1}] end]
        }
    }
    return $d
}

proc kv_get {d k {def ""}} {
    if {[dict exists $d $k]} { return [dict get $d $k] }
    return $def
}

# the first line of what stock_restore.sh printed, when it is a plain sentence (shown on the page)
proc stock_msg {result} {
    set line [lindex [split $result "\n"] 0]
    if {[regexp {^[A-Za-z0-9 .,'-]{1,80}$} $line] && ![string match "child process*" $line]} { return $line }
    return "stock restore unavailable"
}

proc cfw_msg {result} {
    set line [string trim [lindex [split $result "\n"] 0]]
    if {$line ne "" && ![string match "child process*" $line]} {
        return [json_esc [string range $line 0 159]]
    }
    return "CFW update check failed"
}

proc telnet_running {} {
    expr {![catch {exec pidof telnetd}]}
}

proc telnet_flag {} {
    global moddir
    file exists [file join $moddir telnet_enable]
}

proc telnet_set {on} {
    global moddir
    set flag [file join $moddir telnet_enable]
    if {$on} {
        # Never start telnet unless our bound /etc/shadow is active
        set ok 0
        catch {
            set f [open /proc/mounts r]
            set m [read $f]
            close $f
            if {[string first " /etc/shadow " $m] >= 0} { set ok 1 }
        }
        if {!$ok} { return "root password shadow not mounted" }
        set f [open $flag w]
        close $f
        if {![telnet_running]} {
            catch {exec /bin/sh -c {
                if [ -x /usr/sbin/telnetd ]; then /usr/sbin/telnetd -l /bin/login </dev/null >/dev/null 2>&1
                elif [ -x /sbin/telnetd ]; then /sbin/telnetd -l /bin/login </dev/null >/dev/null 2>&1
                else busybox telnetd -l /bin/login </dev/null >/dev/null 2>&1; fi
            }}
        }
        if {![telnet_running]} { return "could not start telnetd" }
        log "telnet enabled (port 23)"
    } else {
        catch {file delete -force $flag}
        catch {exec killall telnetd}
        log "telnet disabled"
    }
    return ""
}

# ---- printer password = the root password in mod/shadow ($5$ = SHA-256 crypt, made by busybox mkpasswd) ----
proc shadow_read {} {
    global shadowfile
    if {[catch {set f [open $shadowfile r]; set d [read $f]; close $f}]} { return "" }
    return $d
}

proc shadow_root_hash {} {
    foreach l [split [shadow_read] "\n"] {
        if {[string match "root:*" $l]} { return [lindex [split $l :] 1] }
    }
    return ""
}

# the hash of pw with the given salt ("" when mkpasswd fails); the password goes in on stdin, never in a command line
proc pw_hash {pw salt} {
    if {[catch {exec mkpasswd -P 0 -m sha256 -S $salt << "$pw\n"} h]} { return "" }
    return [string trim $h]
}

# "" = the password is right, else the message for the page
proc auth_check {pw} {
    global auth_fails auth_until
    set now [clock seconds]
    if {$now < $auth_until} { return "too many wrong passwords, try again in [expr {($auth_until - $now + 59) / 60}] min" }
    if {$pw eq ""} { return "password required" }
    set h [shadow_root_hash]
    if {![regexp {^\$5\$([^$]+)\$[./0-9A-Za-z]+$} $h -> salt]} {
        log "password check unavailable: no usable root hash"
        return "password check unavailable"
    }
    set got [pw_hash $pw $salt]
    if {$got eq ""} { log "password check unavailable: mkpasswd failed"; return "password check unavailable" }
    if {$got eq $h} { set auth_fails 0; return "" }
    incr auth_fails
    log "wrong password ($auth_fails)"
    if {$auth_fails >= 5} {
        set auth_until [expr {$now + 300}]; set auth_fails 0
        log "5 wrong passwords: critical actions locked for 5 min"
    }
    return "wrong password"
}

# a protected body is "<payload>\nauth:<password>" -> {payload password}
proc take_auth {body} {
    set i [string last "\nauth:" $body]
    if {$i < 0} { return [list $body ""] }
    return [list [string range $body 0 $i-1] [string range $body [expr {$i + 6}] end]]
}

# new root password: "" = done, else the error. Atomic (temp file + rename), the old file stays as shadow.bak.
proc pw_set {new} {
    global shadowfile etcshadow
    if {[string length $new] < 1 || [string length $new] > 64 || [string first "\n" $new] >= 0 || [string first "\r" $new] >= 0} {
        return "the new password needs 1 to 64 characters"
    }
    if {[catch {string map {" " ""} [string trim [exec od -An -tx1 -N8 /dev/urandom]]} salt] || [string length $salt] != 16} {
        set salt [format %016x [clock microseconds]]
    }
    set h [pw_hash $new $salt]
    if {![regexp {^\$5\$[^$]+\$[./0-9A-Za-z]+$} $h]} { return "hashing failed" }
    set out {}
    set found 0
    foreach l [split [shadow_read] "\n"] {
        if {[string match "root:*" $l]} {
            set f [split $l :]
            set l [join [lreplace $f 1 1 $h] :]
            set found 1
        }
        lappend out $l
    }
    if {!$found} { return "no root entry in the shadow file" }
    set tmp $shadowfile.new
    if {[catch {
        exec cp $shadowfile $shadowfile.bak
        set f [open $tmp w]; puts -nonewline $f [join $out "\n"]; close $f
        exec chmod 600 $tmp $shadowfile.bak
        exec sync
    } e]} { catch {file delete $tmp}; return "could not write the shadow file ($e)" }
    if {[shadow_root_hash_of $tmp] ne $h} { catch {file delete $tmp}; return "read-back of the new shadow file failed" }
    if {[catch {exec mv -f $tmp $shadowfile; exec sync} e]} { return "could not replace the shadow file ($e)" }
    # /etc/shadow is a bind mount of the OLD file (now replaced, so a second bind cannot stack on it): unmount, bind the new one.
    # A power cut here loses nothing: the rename above is atomic and hook.sh binds the file again at the next boot.
    if {![catch {exec grep -q " $etcshadow " /proc/mounts}]} {
        catch {exec umount $etcshadow}
        set bound 0
        for {set k 0} {$k < 5 && !$bound} {incr k} {
            if {[catch {exec mount -o bind $shadowfile $etcshadow} e]} { log "password: bind attempt $k failed: $e"; after 200 } else { set bound 1 }
        }
        if {!$bound} { return "saved, but /etc/shadow was not updated: restart the printer" }
    }
    return ""
}

proc shadow_root_hash_of {file} {
    if {[catch {set f [open $file r]; set d [read $f]; close $f}]} { return "" }
    foreach l [split $d "\n"] {
        if {[string match "root:*" $l]} { return [lindex [split $l :] 1] }
    }
    return ""
}

# ---- login sessions (for the writes of the page): a random token kept in memory only, sent as X-SG-Token ----
proc mono {} {
    if {[catch {set f [open /proc/uptime r]; set d [read $f]; close $f}]} { return [clock seconds] }
    return [expr {int([lindex $d 0])}]
}

proc sess_purge {} {
    global sess
    set now [mono]
    foreach {t e} $sess { if {$e <= $now} { dict unset sess $t } }
}

# the seconds left of the login of this request (0 = not logged in); touch = restart the time limit
proc sess_left {touch} {
    global sess sess_ttl req_tok
    sess_purge
    if {$req_tok eq "" || ![dict exists $sess $req_tok]} { return 0 }
    if {$touch} { dict set sess $req_tok [expr {[mono] + $sess_ttl}] }
    return [expr {[dict get $sess $req_tok] - [mono]}]
}

proc sess_new {} {
    global sess sess_ttl
    sess_purge
    if {[catch {string map {" " ""} [string trim [exec od -An -tx1 -N16 /dev/urandom]]} tok] || ![regexp {^[0-9a-f]{32}$} $tok]} { return "" }
    while {[dict size $sess] >= 20} {                      ;# never more than 20 logins: the oldest goes
        set oldt ""; set olde 0
        foreach {t e} $sess { if {$oldt eq "" || $e < $olde} { set oldt $t; set olde $e } }
        dict unset sess $oldt
    }
    dict set sess $tok [expr {[mono] + $sess_ttl}]
    return $tok
}

# a command for libsgtap: temp file + rename, so it never reads half a line
proc send_cmd {line} {
    global livedir seq
    file mkdir $livedir
    # fixed width, so the ids sort in order (jimsh's format ignores zero padding)
    set id [clock milliseconds][string range 0000[expr {[incr seq] % 10000}] end-3 end]
    set f [open $livedir/.tmp$id w]
    $f puts -nonewline $line                  ;# no line break: libsgtap compares some commands exactly
    $f close
    file rename $livedir/.tmp$id $livedir/cmd.$id
    log "cmd $id: $line"
    return $id
}

proc valid_k {k} {
    if {![regexp {^-?[0-9]+(\.[0-9]+)?$} $k]} { return 0 }
    set a [expr {abs($k)}]
    expr {$a >= 1 && $a <= 100000}
}

# vat temperatures: same range as libsgtap (sgheat.c)
proc valid_t {t max} {
    expr {[regexp {^[1-9][0-9]$} $t] && $t >= 20 && $t <= $max}
}

# dynamic wait: same ranges as libsgtap (sgwait.c)
proc valid_wait {g w m} {
    expr {$g >= 0.05 && $g <= 20 && $w >= 0.6 && $w <= 600 && $m >= 0.6}
}

# tilt profile: same ranges as libsgtap (sgtilt.c tp_valid)
proc valid_tilt {vals} {
    if {[llength $vals] != 13} { return 0 }
    set i 0
    foreach v $vals {
        if {![regexp {^(0|[1-9][0-9]{0,2})$} $v]} { return 0 }   ;# no leading 0 (octal in expr)
        if {$i == 0} {
            if {$v > 999} { return 0 }
        } elseif {$i in {5 6 11 12}} {
            if {$v % 2 || ($v != 0 && ($v < 10 || $v > 120))} { return 0 }
        } elseif {$v % 2 || $v < 10 || $v > 144} { return 0 }
        incr i
    }
    return 1
}

# slow layers: same set rules as libsgtap (sgtilt.c sl_valid)
proc valid_slowset {vals} {
    if {[llength $vals] != 6} { return 0 }
    set i 0
    foreach v $vals {
        if {![regexp {^(0|[1-9][0-9]{0,2})$} $v] || $v % 2} { return 0 }
        if {$i >= 4} {
            if {$v != 0 && ($v < 10 || $v > 120)} { return 0 }
        } elseif {$v < 10 || $v > 144} { return 0 }
        incr i
    }
    return 1
}

# layer list -> {layers ranges} or error "line N: ..." (sgtilt.c sl_parse)
proc slow_parse {text} {
    set rs {}
    set ln 0
    foreach line [split $text \n] {
        incr ln
        set i [string first # $line]
        if {$i >= 0} { set line [string range $line 0 $i-1] }
        foreach tok [split [string map {, " " \t " " \r " "} $line] " "] {
            if {$tok eq ""} continue
            if {[regexp {^([1-9][0-9]{0,5})(-([1-9][0-9]{0,5}))?$} $tok -> a - b]} {
                if {$b eq ""} { set b $a }
                if {$a <= 100000 && $b <= 100000 && $b >= $a} {
                    lappend rs [list $a $b]
                    continue
                }
            }
            return -code error "line $ln: '$tok' is not a layer or range"
        }
    }
    if {[llength $rs] > 512} { return -code error "more than 512 ranges" }
    set m {}
    foreach r [lsort -integer -index 0 $rs] {
        lassign $r a b
        if {[llength $m] && $a <= [lindex $m end 1] + 1} {
            if {$b > [lindex $m end 1]} { lset m end 1 $b }
        } else {
            lappend m [list $a $b]
        }
    }
    set nl 0
    foreach r $m { incr nl [expr {[lindex $r 1] - [lindex $r 0] + 1}] }
    list $nl [llength $m]
}

# print file name without extension: one path element, no control characters
proc valid_stem {n} {
    expr {$n ne "" && [string length $n] <= 150 && ![regexp {[/\\\x01-\x1f]} $n] &&
          [string index $n 0] ne "."}
}

# settings profile name (sgwait.c prof_name): letters, digits, space - _ . ; 1-32 characters, no space at either end, not starting with a dot;
# "Standard" is the unnamed snapshot (no name in the command)
proc valid_profile {n} {
    expr {[regexp {^[A-Za-z0-9_.-]([A-Za-z0-9 _.-]{0,30}[A-Za-z0-9_.-])?$} $n] && [string index $n 0] ne "." && [string tolower $n] ne "standard"}
}

# one backup of the saved machine settings file; keeps the newest 10
proc mach_backup {label} {
    global mfile mbakdir
    file mkdir $mbakdir
    regsub -all {[^A-Za-z0-9_-]} $label _ label
    set name [clock format [clock seconds] -format {%Y%m%d_%H%M%S}]_[string range $label 0 39].bin
    file copy -force $mfile $mbakdir/$name
    set all [lsort [glob -nocomplain -directory $mbakdir *.bin]]
    while {[llength $all] > 10} { file delete [lindex $all 0]; set all [lrange $all 1 end] }
    return $name
}

# ---------- opt-in features (things that may not be revertable, or that open the printer wider) ----------
# sglog/optin.txt: one line "<feature> <unix time>" per feature the owner switched on (password asked). Off = the line is removed.
set optin_feats {gaugefw terminal}
proc optin_read {} {
    global csvdir optin_feats
    set d {}
    catch {
        set f [open $csvdir/optin.txt r]
        foreach line [split [$f read] "\n"] {
            if {[regexp {^([a-z0-9]+) ([0-9]+)$} [string trim $line] -> k t] && $k in $optin_feats} { dict set d $k $t }
        }
        $f close
    }
    return $d
}
proc optin_has {k} { dict exists [optin_read] $k }
proc optin_set {k on} {
    global csvdir
    set d [optin_read]
    if {$on} { dict set d $k [clock seconds] } else { catch {dict unset d $k} }
    file mkdir $csvdir
    set f [open $csvdir/optin.txt.new w]
    foreach {kk t} $d { $f puts "$kk $t" }
    $f close
    file rename -force $csvdir/optin.txt.new $csvdir/optin.txt
}
proc optin_json {} {
    global optin_feats
    set d [optin_read]
    set o {}
    foreach k $optin_feats { lappend o "\"$k\":[expr {[dict exists $d $k] ? [dict get $d $k] : 0}]" }
    return "\{[join $o ,]\}"
}

# the printer is idle = no job session in live.json (the logger's view, also after the finished screen)
proc printer_idle {} {
    global livedir
    if {[catch {set f [open $livedir/live.json r]; set t [$f read]; $f close}]} { return 0 }
    expr {![regexp {"job":\{"active":1} $t]}
}

proc md5_of {fn} {
    if {[catch {exec md5sum $fn} r]} { return "" }
    lindex $r 0
}

# ---------- 16K strain gauge board firmware (opt-in "gaugefw") ----------
# Images: mod/gaugefw/<n>_<name>/upgrade_cbd_app_lcd_strain_gauge_1.1.0.bin + MD5SUMS (tools/build_mod.sh, tools/gauge_fw.py). The app sends
# the resources file to the board's bootloader at every boot: installing = replacing that file, the board takes it at the next power cycle.
set gf_res /customer/resources/upgrade_cbd_app_lcd_strain_gauge_1.1.0.bin
set gf_dir [file join $moddir gaugefw]
proc gf_images {} {
    global gf_dir
    set d {}
    catch {
        set f [open $gf_dir/MD5SUMS r]
        foreach line [split [$f read] "\n"] {
            if {[regexp {^([0-9a-f]{32})  ([0-9a-z_]+)/upgrade_cbd_app_lcd_strain_gauge_1\.1\.0\.bin$} $line -> m n]} {
                regsub {^[0-9]+_} $n "" k
                dict set d $k [list $m [expr {$k eq "stock" ? "" : "$gf_dir/$n/upgrade_cbd_app_lcd_strain_gauge_1.1.0.bin"}]]
            }
        }
        $f close
    }
    return $d
}
proc gf_state {md5} {
    foreach {k v} [gf_images] { if {[lindex $v 0] eq $md5} { return $k } }
    return unknown
}
proc gf_info {} {
    global gf_res csvdir
    set ims [gf_images]
    set have [expr {[file exists $gf_res] && [dict size $ims] > 0}]
    set md5 [expr {[file exists $gf_res] ? [md5_of $gf_res] : ""}]
    set list {}
    foreach {k v} $ims { if {$k ne "stock"} { lappend list "\"$k\"" } }
    set bak [file exists $csvdir/gaugefw_backup/[file tail $gf_res]]
    return "{\"avail\":[expr {$have ? "true" : "false"}],\"md5\":\"$md5\",\"state\":\"[gf_state $md5]\",\"images\":\[[join $list ,]\],\"backup\":[expr {$bak ? "true" : "false"}],\"optin\":[expr {[optin_has gaugefw] ? "true" : "false"}],\"idle\":[expr {[printer_idle] ? "true" : "false"}]}"
}
# install image k (or "stock" = the backup made before the first install); "" = ok, else the reason
proc gf_install {k} {
    global gf_res csvdir
    set ims [gf_images]
    set bakdir $csvdir/gaugefw_backup
    set bak $bakdir/[file tail $gf_res]
    if {![file exists $gf_res]} { return "no strain gauge firmware file on this printer" }
    if {$k eq "stock"} {
        if {![file exists $bak]} { return "no backup of the original file" }
        set src $bak
        set want [md5_of $bak]
    } else {
        if {![dict exists $ims $k] || $k eq "stock"} { return "unknown image" }
        lassign [dict get $ims $k] want src
        if {[md5_of $src] ne $want} { return "the image does not match its MD5SUMS" }
    }
    # the first install keeps the original file (never overwritten later)
    if {![file exists $bak]} {
        file mkdir $bakdir
        file copy $gf_res $bak.new
        if {[md5_of $bak.new] ne [md5_of $gf_res]} { file delete $bak.new; return "backup failed" }
        file rename $bak.new $bak
        log "gauge firmware: original backed up ([md5_of $bak])"
    }
    file copy -force $src $gf_res.new
    if {[md5_of $gf_res.new] ne $want} { file delete $gf_res.new; return "copy failed (md5)" }
    file rename -force $gf_res.new $gf_res
    catch {exec sync}
    if {[md5_of $gf_res] ne $want} { return "read back failed" }
    log "gauge firmware: $k installed ($want), takes effect after a power cycle"
    # remember the choice: a USB update rewrites /customer/resources with the stock file (gf_keep puts the choice back)
    if {$k eq "stock"} {
        file delete $csvdir/GAUGEFW
    } else {
        set f [open $csvdir/GAUGEFW.new w]; puts $f "$k $want"; close $f
        file rename -force $csvdir/GAUGEFW.new $csvdir/GAUGEFW
    }
    return ""
}

# at start (and every minute until it is done): the gauge image chosen in the dashboard (sglog/GAUGEFW "<key> <md5>") is put back when
# /customer/resources holds another one (a USB update writes the stock file). Only the file is copied, as the installer does; the
# board takes it at the next power cycle. Delete sglog/GAUGEFW (or install "stock") to stop it.
proc gf_keep {} {
    global gf_res csvdir
    if {![file exists $csvdir]} { after 60000 gf_keep; return }
    if {[catch {set f [open $csvdir/GAUGEFW r]; set l [string trim [$f read]]; $f close}]} return
    if {![regexp {^([a-z0-9]+) ([0-9a-f]{32})$} $l -> k want] || ![file exists $gf_res]} return
    if {[md5_of $gf_res] eq $want} return
    set ims [gf_images]
    if {![dict exists $ims $k] || [lindex [dict get $ims $k] 0] ne $want} { log "gauge firmware: chosen image $k not in this build, not restored"; return }
    set m [gf_install $k]
    log "gauge firmware: $k put back after an update[expr {$m eq "" ? ", takes effect after the next power cycle" : ": $m"}]"
}

# ---------- diagnostics (read only, login) ----------
# a fixed list of shell snippets per topic; each runs with stderr merged, its output cut to 8 KB
proc diag_run {title sh} {
    catch {exec sh -c "{ $sh ; } 2>&1 | tail -c 8192"} r
    regsub {\n?child process exited abnormally$} $r "" r
    return "### $title\n[string trimright $r]\n\n"
}
# one TCP request with a short read window (the printer's own address as the browser reached it)
proc diag_tcp {host port req} {
    if {[catch {socket stream $host:$port} s]} { return "connect to $host:$port failed: $s" }
    set out ""
    catch {
        $s puts -nonewline $req; $s flush; $s ndelay 1
        for {set i 0} {$i < 15} {incr i} {
            after 100
            if {![catch {$s read} d]} { append out $d }
            if {[string length $out] > 0 && [$s eof]} break
        }
    }
    catch {$s close}
    if {$out eq ""} { return "connected to $host:$port, no answer within 1.5 s" }
    return [string range $out 0 1500]
}
proc diag_report {topic host} {
    global moddir csvdir mfile
    set L /media/mmcblk0p2
    set r "saturn4-fw diagnostics: $topic, [clock format [clock seconds] -format {%Y-%m-%d %H:%M:%S} -gmt 1] UTC\n\n"
    if {$topic in {camera all}} {
        append r [diag_run "camera relay (sgcam) files" "ls -l $moddir/sgcam $moddir/sgcam_disable"]
        append r [diag_run "camera processes" "ps | grep -i -e sgcam -e rtsp -e aic -e camera -e video | grep -v grep"]
        append r "### sgcam /status (port 8091)\n[diag_tcp $host 8091 "GET /status HTTP/1.0\r\nHost: $host\r\n\r\n"]\n\n"
        append r "### app RTSP server (port 554, OPTIONS)\n[diag_tcp $host 554 "OPTIONS rtsp://$host:554/ RTSP/1.0\r\nCSeq: 1\r\n\r\n"]\n\n"
        append r [diag_run "sgcam log (last 40 lines)" "tail -n 40 /tmp/sgcam.log"]
        append r [diag_run "video devices" "ls -l /dev/video* /dev/v4l 2>&1; for d in /sys/class/video4linux/*; do \[ -e \$d/name \] && echo \"\$d: \$(cat \$d/name)\"; done"]
        append r [diag_run "USB devices" "for d in /sys/bus/usb/devices/*; do \[ -f \$d/idVendor \] && echo \"\$(basename \$d) \$(cat \$d/idVendor):\$(cat \$d/idProduct) \$(cat \$d/manufacturer 2>/dev/null) \$(cat \$d/product 2>/dev/null) speed=\$(cat \$d/speed 2>/dev/null)\"; done"]
        append r [diag_run "USB video interfaces (UVC, class 0e)" "grep -l 0e /sys/bus/usb/devices/*/bInterfaceClass 2>/dev/null || echo none"]
        append r [diag_run "video drivers" "lsmod | grep -e uvc -e videobuf"]
        # the Wi-Fi driver floods the kernel log (AICWFDBG, eapol keys): left out
        append r [diag_run "kernel messages (usb / video / camera)" "dmesg | grep -v -e AICWF -e eapol -e '^key:' | grep -i -e usb -e uvc -e video -e camera -e sensor -e isp -e vif | tail -n 50"]
        append r [diag_run "app log lines (camera / aic / rtsp)" "cat $L/log $L/log1 $L/log2 $L/log/* 2>/dev/null | grep -a -i -e camera -e aic -e rtsp -e video -e uvc -e snapshot | tail -n 50"]
        set cam ""
        catch {
            lassign [mach_read $mfile] ok json
            foreach k {aic_enable aic_capture_position aic_tlp_switch aic_tlp_interval_layers} {
                if {[regexp "\"$k\":(\[-0-9.\]+)" $json -> v]} { append cam "$k = $v\n" }
            }
        }
        append r "### camera settings in the machine file (I208 / I209)\n[expr {$cam eq "" ? "not found" : $cam}]\n"
    }
    if {$topic in {network all}} {
        append r [diag_run "interfaces" "ifconfig"]
        append r [diag_run "routes" "route -n"]
        append r [diag_run "DNS" "cat /etc/resolv.conf"]
        append r [diag_run "listening ports" "netstat -ltnu 2>/dev/null || cat /proc/net/tcp"]
        append r [diag_run "wireless" "cat /proc/net/wireless; iwconfig 2>/dev/null"]
    }
    if {$topic in {system all}} {
        append r [diag_run "versions" "cat $moddir/VERSION $moddir/BUILD $moddir/TARGET; uname -a"]
        append r [diag_run "uptime, load, memory" "uptime; cat /proc/loadavg; free"]
        append r [diag_run "disks" "df -h"]
        append r [diag_run "processes" "ps"]
        append r [diag_run "kill switches (mod/*_disable)" "ls -l $moddir/*_disable 2>/dev/null || echo none"]
        append r [diag_run "mod logs (/tmp/*.log, last 15 lines each)" "for f in /tmp/*.log; do echo \"-- \$f\"; tail -n 15 \$f; done"]
        append r [diag_run "kernel messages (last 40)" "dmesg | tail -n 40"]
        append r [diag_run "opt-in features" "cat $csvdir/optin.txt 2>/dev/null || echo none"]
    }
    if {$topic in {gauge all}} {
        append r [diag_run "gauge firmware file" "ls -l /customer/resources/upgrade_cbd_app_lcd_strain_gauge_*.bin; md5sum /customer/resources/upgrade_cbd_app_lcd_strain_gauge_*.bin; ls -l $csvdir/gaugefw_backup 2>/dev/null"]
        append r [diag_run "app log lines (gauge / ymodem / mcu)" "cat $L/log $L/log1 $L/log2 $L/log/* 2>/dev/null | grep -a -i -e ymodem -e mcu -e strain -e 'read data' -e 'read timeout' | tail -n 50"]
    }
    if {$topic in {logs all}} {
        append r [diag_run "app log files" "ls -l $L/log* $L/log/ 2>/dev/null"]
        append r [diag_run "app log (last 80 lines)" "f=\$(ls -t $L/log $L/log1 $L/log2 $L/log/* 2>/dev/null | head -n 1); echo \"-- \$f\"; tail -n 80 \$f"]
    }
    return $r
}

# ---------- terminal (opt-in "terminal", login; one command at a time, no input) ----------
# The command runs as root in sh (output = stdout + stderr) from the working folder of the last command; "cd" carries on.
# GET /api/term?off=N returns the output from byte N on, the state in headers. A command is stopped after 10 minutes.
set term_dir /tmp/sgterm
set term_pid 0
set term_cwd /
set term_tmr ""
proc term_running {} {
    global term_pid term_dir
    if {!$term_pid} { return 0 }
    catch {wait -nohang $term_pid}
    if {[file exists $term_dir/rc]} { return 0 }
    if {[catch {set f [open /proc/$term_pid/stat r]; set st [$f read]; $f close}]} { return 0 }
    expr {![regexp {^[0-9]+ \(.*\) Z} $st]}
}
# the process and all its children (by the parent pid in /proc/<pid>/stat)
proc term_tree {pid} {
    set kids {}
    foreach d [glob -nocomplain -directory /proc {[0-9]*}] {
        if {![catch {set f [open $d/stat r]; set st [$f read]; $f close}] && [regexp {\) [A-Z] ([0-9]+)} $st -> pp] && $pp == $pid} {
            lappend kids {*}[term_tree [file tail $d]]
        }
    }
    return [concat $pid $kids]
}
proc term_kill {} {
    global term_pid term_tmr
    if {$term_tmr ne ""} { catch {after cancel $term_tmr}; set term_tmr "" }
    if {[term_running]} {
        foreach p [term_tree $term_pid] { catch {exec kill -9 $p} }
        catch {wait -nohang $term_pid}
        log "terminal: command stopped"
    }
}
proc term_start {line} {
    global term_dir term_pid term_cwd term_tmr csvdir
    file mkdir $term_dir
    foreach n {out rc cwd} { file delete $term_dir/$n }
    set f [open $term_dir/cmd.sh w]; $f puts $line; $f close
    set f [open $term_dir/run.sh w]
    $f puts "trap 'rc=\$?; pwd > $term_dir/cwd; echo \$rc > $term_dir/rc' EXIT"
    $f puts "cd \"\$(cat $term_dir/wd)\" 2>/dev/null || cd /"
    $f puts ". $term_dir/cmd.sh"
    $f close
    set f [open $term_dir/wd w]; $f puts -nonewline $term_cwd; $f close
    set term_pid [lindex [exec sh -c "sh $term_dir/run.sh > $term_dir/out 2>&1 < /dev/null" &] 0]
    set term_tmr [after 600000 term_kill]
    # audit trail: every command with its time (the page says so)
    catch {set a [open $csvdir/terminal.log a]; $a puts "[clock format [clock seconds] -format {%Y-%m-%d %H:%M:%S} -gmt 1] $term_cwd\$ [string map {\n { ; }} $line]"; $a close}
}
proc term_poll {c off} {
    global term_dir term_cwd
    set run [term_running]
    if {!$run && [file exists $term_dir/cwd]} {
        catch {set f [open $term_dir/cwd r]; set w [string trim [$f read]]; $f close; if {$w ne ""} { set term_cwd $w }}
    }
    set rc ""
    catch {set f [open $term_dir/rc r]; set rc [string trim [$f read]]; $f close}
    set d ""
    set size 0
    if {[file exists $term_dir/out]} {
        set size [file size $term_dir/out]
        if {$off < $size} { set f [open $term_dir/out r]; $f seek $off; set d [$f read 65536]; $f close }
    }
    set next [expr {$off + [string bytelength $d]}]
    reply $c 200 $d "text/plain; charset=utf-8" [list X-Run $run X-Rc $rc X-Cwd [string map {\r {} \n {}} $term_cwd] X-Off $next X-Size $size Access-Control-Expose-Headers "X-Run, X-Rc, X-Cwd, X-Off, X-Size"]
}

proc handle {c method path query host body origin} {
    global csvdir page mfile mbakdir mach_keys livedir stockscript cfwscript cfwstage stock_ver sess sess_ttl req_tok optin_feats
    if {$method eq "OPTIONS"} { return [reply $c 204 ""] }
    # every write needs a login, except the login itself, the logout and the browser clock (only while it is unset)
    if {$method eq "POST" && [lsearch {/api/login /api/logout /api/clock} $path] < 0 && ![sess_left 1]} {
        return [err $c 401 "login required"]
    }
    switch -- "$method $path" {
        "GET /api/session" {
            set left [sess_left 0]
            reply $c 200 "{\"in\":[expr {$left > 0 ? "true" : "false"}],\"left\":$left,\"ttl\":$sess_ttl}"
        }
        "POST /api/login" {
            if {$origin ne "http://$host:3030"} { return [err $c 403 "open the printer dashboard to log in"] }
            set m [auth_check [string trimright $body "\r\n"]]
            if {$m ne ""} { return [err $c 403 $m] }
            set tok [sess_new]
            if {$tok eq ""} { return [err $c 500 "could not make a login token"] }
            log "login"
            reply $c 200 "{\"ok\":true,\"token\":\"$tok\",\"ttl\":$sess_ttl}"
        }
        "POST /api/logout" {
            if {$req_tok ne ""} { catch {dict unset sess $req_tok} }
            reply $c 200 {{"ok":true}}
        }
        "POST /api/logout_all" {
            set sess {}
            log "all logins ended"
            reply $c 200 {{"ok":true}}
        }
        "GET /" - "GET /index.html" {
            reply $c 302 "" text/plain [list Location "http://$host:3030$page"]
        }
        "GET /api/ping" { reply $c 200 {{"ok":true}} }
        "GET /api/telnet" {
            reply $c 200 "{\"on\":[telnet_running],\"boot\":[telnet_flag]}"
        }
        "POST /api/telnet" {
            set v [string trim $body]
            if {$v ne "0" && $v ne "1"} { return [err $c 400 "expected 0 or 1"] }
            set m [telnet_set $v]
            if {$m ne ""} { return [err $c 500 [json_esc $m]] }
            reply $c 200 "{\"ok\":true,\"on\":[telnet_running],\"boot\":[telnet_flag]}"
        }
        "GET /api/cfw/info" {
            if {[catch {exec /bin/sh $cfwscript info} result]} {
                return [err $c 400 [cfw_msg $result]]
            }
            set d [kv_parse $result]
            reply $c 200 "{\"ok\":true,\"target\":\"[json_esc [kv_get $d TARGET]]\",\"label\":\"[json_esc [kv_get $d LABEL]]\",\"board\":\"[json_esc [kv_get $d BOARD]]\",\"stock_version\":\"[json_esc [kv_get $d STOCK_VERSION]]\",\"build\":\"[json_esc [kv_get $d BUILD]]\"}"
        }
        "POST /api/cfw/stage" {
            if {$origin ne "http://$host:3030"} { return [err $c 403 "open the printer dashboard to update CFW"] }
            if {[string length $body] < 16} { return [err $c 400 "empty update package"] }
            file mkdir $cfwstage
            set f [open [file join $cfwstage upload.b64] w]
            $f puts -nonewline $body
            $f close
            if {[catch {exec /bin/sh $cfwscript stage} result]} {
                log "cfw stage failed: $result"
                return [err $c 400 [cfw_msg $result]]
            }
            set d [kv_parse $result]
            set fjson {}
            foreach fn [split [kv_get $d FILES] ","] {
                if {$fn ne ""} { lappend fjson "\"[json_esc $fn]\"" }
            }
            set farr "\["
            append farr [join $fjson ,] "\]"
            log "cfw staged: [kv_get $d BUILD] ([kv_get $d TARGET], [kv_get $d CHANGED]/[kv_get $d TOTAL] files)"
            reply $c 200 "{\"ok\":true,\"target\":\"[json_esc [kv_get $d TARGET]]\",\"label\":\"[json_esc [kv_get $d LABEL]]\",\"board\":\"[json_esc [kv_get $d BOARD]]\",\"stock_version\":\"[json_esc [kv_get $d STOCK_VERSION]]\",\"build\":\"[json_esc [kv_get $d BUILD]]\",\"date\":\"[json_esc [kv_get $d DATE]]\",\"variant\":\"[json_esc [kv_get $d VARIANT]]\",\"total\":[kv_get $d TOTAL 0],\"changed\":[kv_get $d CHANGED 0],\"need_power_cycle\":[kv_get $d NEED_POWER_CYCLE 0],\"need_sgwebd_restart\":[kv_get $d NEED_SGWEBD_RESTART 0],\"files\":$farr}"
        }
        "POST /api/cfw/apply" {
            if {$origin ne "http://$host:3030"} { return [err $c 403 "open the printer dashboard to update CFW"] }
            set pa [take_auth $body]
            set m [auth_check [lindex $pa 1]]
            if {$m ne ""} { return [err $c 403 $m] }
            if {![regexp {^APPLY CFW (.+)$} [lindex $pa 0] -> want_build]} {
                return [err $c 400 "confirmation required"]
            }
            set st_build ""
            catch {
                set mf [open [file join $cfwstage pkg MANIFEST] r]
                set md [kv_parse [read $mf]]
                close $mf
                set st_build [kv_get $md BUILD]
            }
            if {$st_build eq "" || $st_build ne $want_build} {
                return [err $c 400 "staged package mismatch; please upload again"]
            }
            if {[catch {exec /bin/sh $cfwscript apply} result]} {
                log "cfw apply failed: $result"
                return [err $c 400 [cfw_msg $result]]
            }
            set d [kv_parse $result]
            set npc [kv_get $d NEED_POWER_CYCLE 0]
            set nsr [kv_get $d NEED_SGWEBD_RESTART 0]
            log "cfw applied: [kv_get $d BUILD] (changed=[kv_get $d APPLIED], power_cycle=$npc, sgwebd_restart=$nsr, backup=[kv_get $d BACKUP])"
            reply $c 200 "{\"ok\":true,\"applied\":[kv_get $d APPLIED 0],\"build\":\"[json_esc [kv_get $d BUILD]]\",\"need_power_cycle\":$npc,\"need_sgwebd_restart\":$nsr,\"backup\":\"[json_esc [kv_get $d BACKUP]]\"}"
            if {$nsr} {
                log "sgwebd updated: exiting for watchdog restart"
                after 400 {exit 0}
            }
        }
        "POST /api/cfw/clear" {
            catch {exec /bin/sh $cfwscript clear}
            reply $c 200 {{"ok":true}}
        }
        "GET /api/stock/check" {
            if {[catch {exec /bin/sh $stockscript check} result]} {
                log "stock restore check: $result"
                return [err $c 400 [stock_msg $result]]
            }
            reply $c 200 "{\"ok\":true,\"version\":\"$stock_ver\",\"md5\":\"$result\"}"
        }
        "POST /api/stock/restore" {
            if {$origin ne "http://$host:3030"} { return [err $c 403 "open the printer dashboard to restore stock"] }
            set pa [take_auth $body]
            if {[lindex $pa 0] ne "RESTORE STOCK $stock_ver"} { return [err $c 400 "confirmation text required"] }
            set m [auth_check [lindex $pa 1]]
            if {$m ne ""} { return [err $c 403 $m] }
            if {[catch {exec /bin/sh $stockscript arm} result]} {
                log "stock restore arm: $result"
                return [err $c 400 [stock_msg $result]]
            }
            log "stock restore armed: $result; reboot in 2 s"
            after 2000 {
                if {[catch {exec /bin/sync; exec /sbin/reboot} rbres]} {
                    # never leave the printer armed without a reboot: the next power-on would flash
                    log "stock restore: reboot failed ($rbres), disarming"
                    catch {exec /bin/sh $stockscript disarm} dres
                    log "stock restore disarm: $dres"
                }
            }
            reply $c 200 {{"ok":true,"rebooting":true}}
        }
        "POST /api/password" {
            if {$origin ne "http://$host:3030"} { return [err $c 403 "open the printer dashboard to change the password"] }
            set pa [take_auth $body]
            set m [auth_check [lindex $pa 1]]
            if {$m ne ""} { return [err $c 403 $m] }
            set m [pw_set [lindex $pa 0]]
            if {$m ne ""} { log "password change failed: $m"; return [err $c 400 $m] }
            log "password changed"
            set sess {}
            reply $c 200 {{"ok":true,"loggedout":true}}
        }
        "POST /api/cmd" {
            set cmd [string trim $body]
            set dw ""
            if {[regexp {^tilt ([0-9][0-9 ]*[0-9])$} $cmd -> tv]} {
                if {![valid_tilt [split $tv " "]]} { return [err $c 400 "bad command"] }
            } elseif {$cmd eq "tilt stock"} {
            } elseif {[regexp {^slowset ([0-9][0-9 ]*[0-9])$} $cmd -> sv]} {
                if {![valid_slowset [split $sv " "]]} { return [err $c 400 "bad command"] }
            } elseif {[regexp {^mset ([a-z_]+) (-?[0-9]+) (-?[0-9]+)$} $cmd -> mk mo mn]} {
                if {![dict exists $mach_keys $mk] || $mn < [lindex [dict get $mach_keys $mk] 0] ||
                    $mn > [lindex [dict get $mach_keys $mk] 1]} { return [err $c 400 "bad command"] }
            } elseif {[regexp {^lcdshow ([a-z0-9_-]{1,32}) ([0-9]{1,3}) ([0-9]{1,3})$} $cmd -> ln ld ls]} {
                if {$ld > 100 || $ls < 1 || $ls > 30} { return [err $c 400 "bad command"] }
            } elseif {[regexp {^lcdswap ([a-z0-9_-]{1,32}) [01]$} $cmd]} {
            } elseif {[regexp {^mix ([0-9]{1,4})$} $cmd]} {
            } elseif {$cmd eq "resin off" || ([regexp {^resin (.+)$} $cmd -> rpn] && [valid_profile $rpn])} {
            } elseif {$cmd eq "tl on" || $cmd eq "tl off"} {
            } elseif {[regexp {^waitov [01]$} $cmd]} {
            } elseif {$cmd eq "expo off"} {
            } elseif {[regexp {^expo (-|[0-9]{1,5}) (-|[0-9]{1,5})$} $cmd -> eb en]} {
                if {($eb eq "-" && $en eq "-") || ($eb ne "-" && $eb > 60000) || ($en ne "-" && $en > 60000)} { return [err $c 400 "bad command"] }
            } elseif {$cmd eq "mx on" || $cmd eq "mx off"} {
            } elseif {[regexp {^mx from ([1-9][0-9]{0,4})$} $cmd]} {
            } elseif {[regexp {^mx set ([0-9]{1,5}(\.[0-9]{1,3})?) ([0-9]{1,5}(\.[0-9]{1,3})?) ([0-9]{1,5}(\.[0-9]{1,3})?) ([0-9]{1,5}(\.[0-9]{1,3})?) [01] [01]$} $cmd]} {
                foreach mxt [lrange [split $cmd " "] 2 5] { if {$mxt < 0.1} { return [err $c 400 "bad command"] } }
            } elseif {[regexp {^tiltmode [01]$} $cmd]} {
            } elseif {[regexp {^wtest (stop|start [0-9]{1,2}(\.[0-9]{1,3})? [1-9][0-9]{0,2})$} $cmd]} {
            } elseif {[regexp {^xmove ([0-9]{1,3})(\.[0-9])?$} $cmd -> xi xd]} {
                if {$xi > 140 || ($xi == 140 && $xd ne "" && $xd ne ".0")} { return [err $c 400 "bad command"] }
            } elseif {[regexp {^dynlift ([01]) ([0-9]{3,5}) ([0-9]{2,5}) ([0-9]{1,2}) ([0-9]{1,3})( ([0-9]{1,6}))?$} $cmd -> dlo dll dlw dls dlf dlx dlst]} {
                if {$dll < 100 || $dll > 20000 || $dlw < 50 || $dlw >= $dll || $dls < 1 || $dls > 90 || $dlf < 1 || $dlf > 100} { return [err $c 400 "bad command"] }
                if {$dlst ne "" && ([scan $dlst %d dlsn] != 1 || $dlsn < 1 || $dlsn > 100000)} { return [err $c 400 "bad command"] }
            } elseif {$cmd eq "dynlift reset"} {
            } elseif {[regexp {^gsync ([01] [01] [0-9]{1,3}|search)$} $cmd]} {
            } elseif {[regexp {^(slowlayers|tilt2|joblog) [01]$} $cmd]} {
            } elseif {[regexp {^slowbeep (0|1|test)$} $cmd]} {
            } elseif {[regexp {^gaugerate (0|40|80|120)$} $cmd]} {
            } elseif {$cmd eq "mreload"} {
            } elseif {[regexp {^heatmode [012]$} $cmd]} {
            } elseif {$cmd eq "finok" || [regexp {^(light|sound) [01]$} $cmd]} {
            } elseif {$cmd eq "lcdoff"} {
            } elseif {[regexp {^uisleep ([1-9][0-9]{0,2}) ([1-9][0-9]{0,2})$} $cmd -> ui up]} {
                if {$ui < 5 || $ui > 500 || $up < 5 || $up > 500} { return [err $c 400 "bad command"] }
            } elseif {[regexp {^fan set ([01]) ([0-9]{1,3})$} $cmd -> fe fpct]} {
                if {$fpct < 20 || $fpct > 100} { return [err $c 400 "bad command"] }
            } elseif {[regexp {^fan test ([0-9]{1,3})$} $cmd -> fpct]} {
                if {$fpct < 0 || $fpct > 100} { return [err $c 400 "bad command"] }
            } elseif {[regexp {^peel set ([01]) ([0-9]{2,3}) ([0-9]{2,3}) ([0-9]{1,2}) ([0-9]{1,2}(\.[0-9])?) ([0-9]{1,2}(\.[0-9])?) ([0-9]{1,2}(\.[0-9])?) ([012])( ([0-9]{2,3}))?$} $cmd -> pon pmin pbase pbl pwin - pgrad - pband - pvis - pgpct]} {
                if {$pmin < 40 || $pmin > 130 || $pbase < 60 || $pbase > 140 || $pbase < $pmin || $pbl < 0 || $pbl > 50 || $pwin < 6 || $pwin > 30 || $pgrad < 1 || $pgrad > 30 || $pband < 3 || $pband > 60 || $pband < $pgrad || ($pgpct ne "" && ($pgpct < 50 || $pgpct > 150))} { return [err $c 400 "bad command"] }
            } elseif {[regexp {^settings (save|restore) (.+)$} $cmd -> - pn]} {
                if {![valid_profile $pn]} { return [err $c 400 "bad profile name"] }
            } elseif {[regexp {^waitmin2 ([0-9]+\.?[0-9]*) ([0-9]{1,5})( ([0-9]+\.?[0-9]*))?( ([0-9]+\.?[0-9]*))?( ([0-9]{1,5}))?$} $cmd -> m2 m2n - g2 - w2 - ng2]} {
                # MIN2 N [GRAD2 [WIN2 [NG]]]: the page sends all five since the two-set Dynamic wait; ranges as in libsgtap
                if {$m2 < 0.6 || ($g2 ne "" && ($g2 < 0.05 || $g2 > 20)) || ($w2 ne "" && ($w2 < 0.6 || $w2 > 600))} { return [err $c 400 "bad command"] }
            } elseif {[regexp {^wait ([01]) ([01]) ([0-9]+\.?[0-9]*) ([0-9]+\.?[0-9]*) ([0-9]+\.?[0-9]*)( [01])?( [01])?$} $cmd -> dw wh wg ww wm db wt]} {
                if {![valid_wait $wg $ww $wm]} { return [err $c 400 "bad command"] }
            } elseif {![regexp {^(tare|untare|auto [01]|k (-?[0-9.]+)|heat [01] ([0-9]+) [01] ([0-9]+)( [01])?|settings (save|restore|defaults))$} $cmd -> - k tpre tprint - -] ||
                ($k ne "" && ![valid_k $k]) ||
                ($tpre ne "" && (![valid_t $tpre 50] || ![valid_t $tprint 50]))} {
                return [err $c 400 "bad command"]
            }
            reply $c 200 "{\"ok\":true,\"id\":\"[send_cmd $cmd]\"}"
        }
        "POST /api/slow" {
            set i [string first \n $body]
            set name [string trimright [string range $body 0 $i-1] \r]
            if {$i < 0 || ![valid_stem $name]} { return [err $c 400 "bad file name"] }
            set text [string range $body $i+1 end]
            if {[catch {slow_parse $text} res]} { return [err $c 400 $res] }
            file mkdir $csvdir/layertilt
            set f [open $csvdir/layertilt/.tmp w]
            $f puts -nonewline $text
            $f close
            file rename -force $csvdir/layertilt/.tmp $csvdir/layertilt/$name.txt
            log "slow layers $name: [lindex $res 0] layers, [lindex $res 1] ranges"
            reply $c 200 "{\"ok\":true,\"nl\":[lindex $res 0],\"nr\":[lindex $res 1]}"
        }
        "POST /api/flex" {
            set w [string trim $body]
            if {$w ne "on" && $w ne "off"} { return [err $c 400 "bad flex command"] }
            if {![file exists $mfile]} { return [err $c 400 "no machine settings file"] }
            set bak [mach_backup flex_$w]
            log "flex plate $w: backup $bak"
            reply $c 200 "{\"ok\":true,\"id\":\"[send_cmd "flex $w"]\",\"backup\":\"$bak\"}"
        }
        "POST /api/resin" {
            set i [string first \n $body]
            set name [string trimright [string range $body 0 $i-1] \r]
            if {$i < 0 || ![valid_profile $name] || $name eq "off"} { return [err $c 400 "bad resin name"] }
            set rows {}
            set seen {}
            set cnts {}
            foreach ln [split [string range $body $i+1 end] \n] {
                set ln [string trim $ln]
                if {$ln eq ""} continue
                if {[regexp {^(preheat|printtemp) ([0-9]{2})$} $ln -> ck cv]} {
                    set cv [string trimleft $cv 0]
                    if {$cv eq "" || $cv < 20 || $cv > 50 || [lsearch -glob $cnts "$ck *"] >= 0} { return [err $c 400 "bad line: $ln"] }
                    lappend cnts "$ck $cv"
                    continue
                }
                if {[regexp {^(bottom|transition) ([0-9]{1,3})$} $ln -> ck cv]} {
                    set cv [string trimleft $cv 0]; if {$cv eq ""} { set cv 0 }
                    if {$cv > 200 || [lsearch -glob $cnts "$ck *"] >= 0} { return [err $c 400 "bad line: $ln"] }
                    lappend cnts "$ck $cv"
                    continue
                }
                if {[regexp {^([0-9]{1,4}) ([0-9]{1,5}) ([0-9]{1,5}) ([0-9]{1,6}) ([0-9]{1,6})$} $ln -> um b n wb wn]} {
                } elseif {[regexp {^([0-9]{1,4}) ([0-9]{1,5}) ([0-9]{1,5})$} $ln -> um b n]} {
                    set wb 0; set wn 0
                } else {
                    return [err $c 400 "bad row: $ln"]
                }
                foreach v {um b n wb wn} { set x [string trimleft [set $v] 0]; if {$x eq ""} { set x 0 }; set $v $x }
                if {$um < 1 || $um > 2000 || $b > 60000 || $n > 60000 || $wb > 900000 || $wn > 900000} { return [err $c 400 "row out of range: $ln"] }
                if {$um in $seen} { return [err $c 400 "thickness $um um twice"] }
                lappend seen $um
                lappend rows "$um $b $n $wb $wn"
            }
            if {[llength $rows] < 1 || [llength $rows] > 16} { return [err $c 400 "1 to 16 rows"] }
            file mkdir $csvdir/resins
            set f [open $csvdir/resins/.tmp w]
            puts $f [join [concat $cnts $rows] \n]
            close $f
            file rename -force $csvdir/resins/.tmp $csvdir/resins/$name.txt
            log "resin profile $name: [llength $rows] rows"
            reply $c 200 {{"ok":true}}
        }
        "POST /api/tiltprof" {
            set i [string first \n $body]
            set name [string trimright [string range $body 0 $i-1] \r]
            if {$i < 0 || ![valid_profile $name]} { return [err $c 400 "bad profile name"] }
            set out {}
            set seen {}
            foreach ln [split [string range $body $i+1 end] \n] {
                set ln [string trim $ln]
                if {$ln eq "" || [string index $ln 0] eq "#"} continue
                if {[regexp {^n ([0-9]{1,3})$} $ln -> v]} {
                    set v [string trimleft $v 0]; if {$v eq ""} { set v 0 }
                    set k n
                    set ln "n $v"
                } elseif {[regexp {^(slow|fast) (release|return) ([0-9]{1,3}) ([0-9]{1,3}) ([0-9]{1,3})$} $ln -> st mv v1 a v2]} {
                    foreach x {v1 a v2} { set y [string trimleft [set $x] 0]; if {$y eq ""} { set y 0 }; set $x $y }
                    if {$v1 < 10 || $v1 > 144 || $v2 < 10 || $v2 > 144 || $v1 % 2 || $v2 % 2 || ($a != 0 && ($a < 10 || $a > 120 || $a % 2))} {
                        return [err $c 400 "out of range: $ln"]
                    }
                    set k "$st $mv"
                    set ln "$st $mv $v1 $a $v2"
                } else {
                    return [err $c 400 "bad line: $ln"]
                }
                if {$k in $seen} { return [err $c 400 "twice: $k"] }
                lappend seen $k
                lappend out $ln
            }
            if {[llength $seen] != 5} { return [err $c 400 "a profile needs n and the four moves"] }
            file mkdir $csvdir/tiltprofiles
            set f [open $csvdir/tiltprofiles/.tmp w]
            puts $f "# saturn4-fw tilt profile: stage move first angle then (deg/s, deg, deg/s)"
            puts $f [join $out \n]
            close $f
            file rename -force $csvdir/tiltprofiles/.tmp $csvdir/tiltprofiles/$name.txt
            log "tilt profile $name saved"
            reply $c 200 {{"ok":true}}
        }
        "POST /api/tiltprofdel" {
            set name [string trim $body]
            if {![valid_profile $name]} { return [err $c 400 "bad profile name"] }
            file delete $csvdir/tiltprofiles/$name.txt
            log "tilt profile $name: deleted"
            reply $c 200 {{"ok":true}}
        }
        "POST /api/resindel" {
            set name [string trim $body]
            if {![valid_profile $name]} { return [err $c 400 "bad resin name"] }
            file delete $csvdir/resins/$name.txt
            log "resin profile $name: deleted"
            reply $c 200 {{"ok":true}}
        }
        "POST /api/slowdel" {
            set name [string trim $body]
            if {![valid_stem $name]} { return [err $c 400 "bad file name"] }
            file delete $csvdir/layertilt/$name.txt
            log "slow layers $name: deleted"
            reply $c 200 {{"ok":true}}
        }
        "POST /api/fprof" {
            set i [string first \n $body]
            set name [string trimright [string range $body 0 $i-1] \r]
            set prof [string trim [string range $body $i+1 end]]
            if {$i < 0 || ![valid_stem $name] || ($prof ne "" && ![valid_profile $prof] && $prof ne "Standard")} { return [err $c 400 "bad file or profile name"] }
            file mkdir $csvdir/fileprofile
            if {$prof eq ""} {
                file delete $csvdir/fileprofile/$name.txt
            } else {
                set f [open $csvdir/fileprofile/.tmp w]
                puts $f $prof
                close $f
                file rename -force $csvdir/fileprofile/.tmp $csvdir/fileprofile/$name.txt
            }
            log "file profile $name: [expr {$prof eq "" ? "none" : $prof}]"
            reply $c 200 {{"ok":true}}
        }
        "POST /api/profdel" {
            set name [string trim $body]
            if {![valid_profile $name]} { return [err $c 400 "bad profile name"] }
            file delete $csvdir/profiles/$name.txt
            if {[file isdirectory $csvdir/fileprofile]} {
                foreach f [glob -nocomplain -directory $csvdir/fileprofile *.txt] {
                    if {![catch {set h [open $f]; set v [string trim [read $h]]; close $h}] && $v eq $name} { file delete $f }
                }
            }
            log "profile $name: deleted"
            reply $c 200 {{"ok":true}}
        }
        "POST /api/machine" {
            set lines [split [string trim $body] \n]
            set label [string trim [lindex $lines 0]]
            set pairs {}
            foreach l [lrange $lines 1 end] {
                set l [string trim $l]
                if {$l eq ""} continue
                if {![regexp {^([a-z_]+) (-?[0-9]+)$} $l -> k v] || ![dict exists $mach_keys $k]} {
                    return [err $c 400 "bad setting line"]
                }
                lassign [dict get $mach_keys $k] lo hi
                if {$v < $lo || $v > $hi} { return [err $c 400 "$k outside $lo..$hi"] }
                lappend pairs $k $v
            }
            if {[llength $pairs] == 0 || [llength $pairs] > 80} { return [err $c 400 "no settings"] }
            lassign [mach_read $mfile] ok json crc
            if {!$ok} { return [err $c 400 "the saved settings file is not valid, nothing written"] }
            if {[catch {mach_patch $json $pairs} njson]} { return [err $c 400 $njson] }
            set bak [mach_backup $label]
            set tmp [file dirname $mfile]/.machine_tmp
            if {[catch {
                mach_write $mfile $njson $tmp
                lassign [mach_read $tmp] ok2 j2 c2
            } e] || !$ok2 || $j2 ne $njson} {
                catch {file delete $tmp}
                return [err $c 500 "check after writing failed, nothing changed"]
            }
            file rename -force $tmp $mfile
            log "machine settings: [expr {[llength $pairs] / 2}] changed ($pairs), backup $bak"
            reply $c 200 "{\"ok\":true,\"n\":[expr {[llength $pairs] / 2}],\"backup\":\"$bak\"}"
        }
        "POST /api/machine/set" {
            set pa [take_auth $body]
            set lines [split [string trim [lindex $pa 0]] \n]
            set label [string trim [lindex $lines 0]]
            set pairs {}
            set crit 0
            foreach l [lrange $lines 1 end] {
                set l [string trim $l]
                if {$l eq ""} continue
                if {![regexp {^([a-z0-9_.]+(\[[0-9]\])?) (-?[0-9]+(\.[0-9]+)?)$} $l -> k ki v vf]} {
                    return [err $c 400 "bad setting line"]
                }
                if {[dict exists $mach_keys $k]} {
                    lassign [dict get $mach_keys $k] lo hi
                    if {$v < $lo || $v > $hi} { return [err $c 400 "$k outside $lo..$hi"] }
                }
                if {[mach_critical $k]} { set crit 1 }
                lappend pairs $k $v
            }
            if {[llength $pairs] == 0 || [llength $pairs] > 400} { return [err $c 400 "no settings"] }
            if {$crit} {
                set m [auth_check [lindex $pa 1]]
                if {$m ne ""} { return [err $c 403 $m] }
            }
            lassign [mach_read $mfile] ok json crc
            if {!$ok} { return [err $c 400 "the saved settings file is not valid, nothing written"] }
            set njson $json
            set chg {}
            foreach {k v} $pairs {
                if {[catch {mach_patch_path $njson $k $v} r]} { return [err $c 400 $r] }
                lassign $r njson old
                lappend chg "$k $old->$v"
            }
            set bak [mach_backup $label]
            set tmp [file dirname $mfile]/.machine_tmp
            if {[catch {
                mach_write $mfile $njson $tmp
                lassign [mach_read $tmp] ok2 j2 c2
            } e] || !$ok2 || $j2 ne $njson} {
                catch {file delete $tmp}
                return [err $c 500 "check after writing failed, nothing changed"]
            }
            file rename -force $tmp $mfile
            log "machine settings (panel): [expr {[llength $pairs] / 2}] changed ([join $chg {, }]), backup $bak"
            reply $c 200 "{\"ok\":true,\"n\":[expr {[llength $pairs] / 2}],\"backup\":\"$bak\",\"crit\":$crit}"
        }
        "POST /api/machine/restore" {
            set name [string trim $body]
            if {![regexp {^[0-9]{8}_[0-9]{6}_[A-Za-z0-9_-]{0,40}\.bin$} $name]} { return [err $c 400 "bad backup name"] }
            lassign [mach_read $mbakdir/$name] ok json crc
            if {!$ok} { return [err $c 400 "that backup is not valid"] }
            set bak [mach_backup before_restore]
            set tmp [file dirname $mfile]/.machine_tmp
            file copy -force $mbakdir/$name $tmp
            lassign [mach_read $tmp] ok2 j2 c2
            if {!$ok2} { catch {file delete $tmp}; return [err $c 500 "check after copying failed, nothing changed"] }
            file rename -force $tmp $mfile
            log "machine settings: restored $name (before: $bak)"
            reply $c 200 "{\"ok\":true,\"backup\":\"$bak\"}"
        }
        "POST /api/machine/delete" {
            set name [string trim $body]
            if {![regexp {^[0-9]{8}_[0-9]{6}_[A-Za-z0-9_-]{0,40}\.bin$} $name]} { return [err $c 400 "bad backup name"] }
            if {![file isfile $mbakdir/$name]} { return [err $c 404 "no such backup"] }
            file delete $mbakdir/$name
            log "machine settings: deleted backup $name"
            reply $c 200 "{\"ok\":true}"
        }
        "POST /api/wtdel" {
            set running ""
            catch {
                set f [open $livedir/live.json]
                set txt [$f read]
                $f close
                regexp {"wt":\{"st":1,.*?"file":"([^"]*)"} $txt -> running
            }
            set n 0
            set skipped {}
            foreach l [split $body \n] {
                set name [string trim $l]
                if {$name eq ""} continue
                if {![regexp {^waittest_[0-9]\.[0-9]{3}mm_(boot[0-9]+|[0-9]{8}_[0-9]{6})\.csv$} $name] || $name eq $running} {
                    lappend skipped $name
                    continue
                }
                file delete $csvdir/waittest/$name
                incr n
            }
            log "wait test logs deleted: $n, skipped: [llength $skipped]"
            reply $c 200 "{\"ok\":true,\"deleted\":$n,\"skipped\":[llength $skipped]}"
        }
        "POST /api/logdel" {
            set running ""
            catch {
                set f [open $livedir/live.json]
                set txt [$f read]
                $f close
                regexp {"job":\{"active":1,"phase":"[^"]*","layer":-?[0-9]+,"csv":"([^"]*)"} $txt -> running
            }
            set n 0
            set skipped {}
            foreach l [split $body \n] {
                set name [string trim $l]
                if {$name eq ""} continue
                if {![regexp {^(boot[0-9]+|[0-9]{8}_[0-9]{6})_[A-Za-z0-9_.-]+\.csv$} $name] || $name eq $running} {
                    lappend skipped $name
                    continue
                }
                file delete $csvdir/$name
                file delete $csvdir/[file rootname $name].txt
                file delete $csvdir/[file rootname $name].h264
                file delete /media/mmcblk0p3/.timelapse/[file rootname $name].h264
                incr n
            }
            log "job logs deleted: $n, skipped: [llength $skipped]"
            reply $c 200 "{\"ok\":true,\"deleted\":$n,\"skipped\":[llength $skipped]}"
        }
        "POST /api/tldel" {
            set running ""
            catch {
                set f [open $livedir/live.json]
                set txt [$f read]
                $f close
                regexp {"job":\{"active":1,"phase":"[^"]*","layer":-?[0-9]+,"csv":"([^"]*)"} $txt -> running
            }
            set n 0
            set skipped {}
            foreach l [split $body \n] {
                set name [string trim $l]
                if {$name eq ""} continue
                if {![regexp {^(boot[0-9]+|[0-9]{8}_[0-9]{6})_[A-Za-z0-9_.-]+\.csv$} $name] || $name eq $running} {
                    lappend skipped $name
                    continue
                }
                set had 0
                foreach fn [list $csvdir/[file rootname $name].h264 /media/mmcblk0p3/.timelapse/[file rootname $name].h264] {
                    if {[file exists $fn]} { file delete $fn; set had 1 }
                }
                incr n $had
            }
            log "timelapses deleted: $n, skipped: [llength $skipped]"
            reply $c 200 "{\"ok\":true,\"deleted\":$n,\"skipped\":[llength $skipped]}"
        }
        "POST /api/clock" {
            set t [string trim $body]
            if {![regexp {^(20[0-9][0-9])-([01][0-9])-([0-3][0-9]) ([0-2][0-9]):([0-5][0-9]):([0-5][0-9])$} $t -> y mo d h mi se] ||
                $y < 2024 || $y > 2039 || $mo < 1 || $mo > 12 || $d < 1 || $d > 31 || $h > 23} {
                return [err $c 400 "bad time"]
            }
            if {[clock seconds] >= 1577836800} { return [reply $c 200 {{"ok":true,"set":false}}] }
            if {[catch {exec date -u -s $t}]} { return [err $c 500 "could not set the clock"] }
            log "clock set from the browser: $t"
            reply $c 200 {{"ok":true,"set":true}}
        }
        "GET /api/optin" { reply $c 200 [optin_json] }
        "POST /api/optin" {
            if {$origin ne "http://$host:3030"} { return [err $c 403 "open the printer dashboard to change this"] }
            set pa [take_auth $body]
            if {![regexp {^([a-z0-9]+) (on|off)$} [string trim [lindex $pa 0]] -> k v] || $k ni $optin_feats} { return [err $c 400 "bad request"] }
            if {$v eq "on"} {
                set m [auth_check [lindex $pa 1]]
                if {$m ne ""} { return [err $c 403 $m] }
            }
            optin_set $k [expr {$v eq "on"}]
            if {$v eq "off" && $k eq "terminal"} { term_kill }
            log "opt-in $k $v"
            reply $c 200 "{\"ok\":true,\"optin\":[optin_json]}"
        }
        "GET /api/gaugefw" { reply $c 200 [gf_info] }
        "GET /api/screen" {
            # read-only copy of the touch screen (framebuffer) to /tmp/sgweb/screen.raw; the page draws it from the geometry
            set g {}
            foreach k {virtual_size bits_per_pixel stride pan rotate modes} {
                set v ""
                catch {set f [open /sys/class/graphics/fb0/$k r]; set v [string trim [$f read]]; $f close}
                lappend g "\"$k\":\"[json_esc $v]\""
            }
            if {[catch {exec cat /dev/fb0 > $livedir/screen.raw}]} { return [err $c 500 "cannot read the screen"] }
            reply $c 200 "{[join $g ,],\"file\":\"$livedir/screen.raw\"}"
        }
        "POST /api/gaugefw" {
            if {$origin ne "http://$host:3030"} { return [err $c 403 "open the printer dashboard to install this"] }
            set pa [take_auth $body]
            if {![regexp {^INSTALL ([a-z0-9]+)$} [string trim [lindex $pa 0]] -> k]} { return [err $c 400 "confirmation text required"] }
            if {![optin_has gaugefw]} { return [err $c 403 "switch on the opt-in for the gauge firmware first"] }
            set m [auth_check [lindex $pa 1]]
            if {$m ne ""} { return [err $c 403 $m] }
            if {![printer_idle]} { return [err $c 409 "the printer is printing"] }
            set m [gf_install $k]
            if {$m ne ""} { log "gauge firmware $k: $m"; return [err $c 500 [json_esc $m]] }
            reply $c 200 "{\"ok\":true,\"info\":[gf_info]}"
        }
        "GET /api/diag" {
            if {[sess_left 0] <= 0} { return [err $c 401 "login required"] }
            if {![regexp {(^|&)t=([a-z]+)(&|$)} $query -> - t] || $t ni {camera network system gauge logs all}} { return [err $c 400 "bad topic"] }
            reply $c 200 [diag_report $t $host] "text/plain; charset=utf-8"
        }
        "GET /api/term" {
            if {[sess_left 0] <= 0} { return [err $c 401 "login required"] }
            if {![optin_has terminal]} { return [err $c 403 "the terminal is not switched on"] }
            set off 0
            regexp {(^|&)off=([0-9]+)(&|$)} $query -> - off
            term_poll $c $off
        }
        "POST /api/term" {
            if {$origin ne "http://$host:3030"} { return [err $c 403 "open the printer dashboard to use the terminal"] }
            if {![optin_has terminal]} { return [err $c 403 "the terminal is not switched on"] }
            set line [string trim $body]
            if {$line eq ""} { return [err $c 400 "empty command"] }
            if {[term_running]} { return [err $c 409 "a command is still running"] }
            term_start $line
            reply $c 200 {{"ok":true}}
        }
        "POST /api/term/kill" {
            term_kill
            reply $c 200 {{"ok":true}}
        }
        "POST /api/calib" {
            if {![regexp {(^|&)k=(-?[0-9.]+)(&|$)} $query -> - k] || ![valid_k $k]} {
                return [err $c 400 "bad k"]
            }
            file mkdir $csvdir
            set f [open $csvdir/calibration.log a]
            $f puts "[clock format [clock seconds] -format {%Y-%m-%d %H:%M:%S} -gmt 1] k=$k [string map {\n { } \r {}} $body]"
            $f close
            reply $c 200 "{\"ok\":true,\"id\":\"[send_cmd "k $k"]\"}"
        }
        default {
            if {$path in {/ /index.html /api/ping /api/telnet /api/cfw/info /api/cfw/stage /api/cfw/apply /api/cfw/clear /api/stock/check /api/stock/restore /api/password /api/cmd /api/calib /api/slow /api/slowdel /api/resin /api/resindel /api/tiltprof /api/tiltprofdel /api/fprof /api/profdel /api/flex /api/machine /api/machine/restore /api/machine/delete /api/logdel /api/tldel /api/clock /api/optin /api/gaugefw /api/diag /api/term /api/term/kill}} {
                err $c 405 "method not allowed"
            } else {
                err $c 404 "not found"
            }
        }
    }
}

# non-blocking reads (a browser may open a connection and send nothing for a while);
# a request is handled once its headers and body are complete, then the connection closes
proc drop {c} {
    global buf tmr ext
    catch {if {[info exists tmr($c)]} { after cancel $tmr($c); unset tmr($c) }}
    catch {$c close}
    catch {unset buf($c)}
    catch {unset ext($c)}
}

proc on_read {c} {
    global buf tmr ext
    if {[catch {$c read} d] || ($d eq "" && [$c eof])} { return [drop $c] }
    append buf($c) $d
    set r $buf($c)
    set i [string first "\r\n\r\n" $r]
    if {$i < 0} {
        if {[string length $r] > 16384} { drop $c }
        return
    }
    set head [split [string range $r 0 $i-1] \n]
    set reqline [string trimright [lindex $head 0] \r]
    set method ""
    set path ""
    set query ""
    set req_ok [regexp {^([A-Z]+) ([^ ?]*)(\?([^ ]*))? HTTP/1\.[01]$} $reqline -> method path - query]
    set len 0
    set host ""
    set origin ""
    global req_tok
    set req_tok ""
    foreach h [lrange $head 1 end] {
        regexp -nocase {^x-sg-token: *([0-9a-f]{32})} $h -> req_tok
        regexp -nocase {^content-length: *([0-9]+)} $h -> len
        regexp -nocase {^host: *([^:\r]+)} $h -> host
        regexp -nocase {^origin: *(https?://[^\r ]+)} $h -> origin
    }
    set maxlen [expr {$req_ok && $method eq "POST" && $path eq "/api/cfw/stage" ? 4194304 : 8192}]
    if {$maxlen > 8192 && ![info exists ext($c)]} {
        set ext($c) 1
        catch {if {[info exists tmr($c)]} { after cancel $tmr($c) }}
        set tmr($c) [after 60000 [list drop $c]]
    }
    if {$len <= $maxlen && [string length $r] < $i + 4 + $len} { return }
    $c readable {}
    $c ndelay 0
    if {[catch {
        if {$len > $maxlen} {
            err $c 413 "body too large"
        } elseif {!$req_ok} {
            err $c 400 "bad request"
        } else {
            handle $c $method $path $query $host [string range $r $i+4 [expr {$i + 3 + $len}]] $origin
        }
    } e]} { log "error: $e" }
    drop $c
}

proc accept {srv} {
    global tmr
    if {[catch {$srv accept} c]} { return }
    $c ndelay 1
    $c readable [list on_read $c]
    set tmr($c) [after 10000 [list drop $c]]
}

foreach port $ports {
    set srv [socket stream.server 0.0.0.0:$port]
    $srv readable [list accept $srv]
    log "sgwebd listening on $port"
}
after 20000 gf_keep
vwait forever
