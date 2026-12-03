#!/bin/sh
# Verified in-place CFW overlay updater (mod/* + app0.sh).
# Never touches U-Boot, kernel, rootfs, /media/mmcblk0p1/ChituUpgrade.bin (stock backup),
# /customer/mod/shadow (password), /customer/mod/telnet_enable, or *_disable flags.
#
# Usage:
#   cfw_update.sh info           Print current target/build metadata
#   cfw_update.sh stage          Decode /tmp/cfw_stage/upload.b64, verify archive, target, MD5s & idle state
#   cfw_update.sh apply          Re-verify staged package, back up /customer/mod, atomically apply & sync
#   cfw_update.sh clear          Remove staged files
#
# Env overrides (for host tests):
#   CFW_CUSTOMER, CFW_LIVE, CFW_STAGE, CFW_BAKDIR, CFW_SKIP_IDLE
set -eu

customer_dir=${CFW_CUSTOMER:-/customer}
mod_dir=$customer_dir/mod
target_file=$mod_dir/TARGET
build_file=$mod_dir/BUILD
live=${CFW_LIVE:-/tmp/sgweb/live.json}
stage_dir=${CFW_STAGE:-/tmp/cfw_stage}
bak_dir=${CFW_BAKDIR:-/media/mmcblk0p2/sglog/mod_backup}

cur_target=""
cur_label=""
cur_board=""
cur_stock_ver=""
cur_heater=1

load_cur_target() {
    [ -r "$target_file" ] || { echo "printer TARGET metadata missing"; return 1; }
    while IFS='=' read -r k v; do
        case "$k" in
            TARGET_ID|TARGET)    cur_target=$v ;;
            TARGET_LABEL|LABEL)  cur_label=$v ;;
            TARGET_BOARD|BOARD)  cur_board=$v ;;
            STOCK_VERSION)       cur_stock_ver=$v ;;
            HAS_HEATER)          [ -n "$v" ] && cur_heater=$v ;;
        esac
    done < "$target_file"
    [ -n "$cur_target" ] && [ -n "$cur_board" ] && [ -n "$cur_stock_ver" ] || {
        echo "printer TARGET metadata incomplete"
        return 1
    }
}

check_idle() {
    [ "${CFW_SKIP_IDLE:-0}" = 1 ] && return 0
    [ -f "$live" ] || { echo "printer status unavailable"; return 1; }
    stamp=$(head -c 90 "$live" | sed -n 's/.*"now":\([0-9]*\)\..*/\1/p')
    case "$stamp" in ''|*[!0-9]*) echo "printer status has no clock"; return 1 ;; esac
    now=$(date +%s)
    [ "$now" -ge "$stamp" ] && [ $((now - stamp)) -le 5 ] || { echo "printer status is stale"; return 1; }
    grep -q '"job":{"active":0,' "$live" || { echo "printer is printing"; return 1; }
    grep -q '"xm":{"pos":[-0-9.]*,"idle":1,"busy":0,' "$live" || { echo "printer is busy or the tilt is not homed"; return 1; }
    if [ "$cur_heater" = 0 ]; then
        grep -q '"heat":null' "$live" || grep -q '"heat":{[^}]*"state":0,[^}]*"printing":0,"pre":0,[^}]*"mix":0,' "$live" || {
            echo "stop resin mixing first"; return 1
        }
    else
        grep -q '"heat":{[^}]*"state":0,[^}]*"printing":0,"pre":0,[^}]*"mix":0,' "$live" || {
            echo "switch resin heating and mixing off first"; return 1
        }
    fi
}

valid_relpath() {
    p=$1
    case "$p" in
        ""|/*|*..*|*\\*|*" "*|*"	"*) return 1 ;;
        app0.sh) return 0 ;;
        mod/shadow|mod/shadow.*|mod/telnet_enable|mod/RELEASE|mod/*_disable) return 1 ;;
        mod/*)
            # Only allow safe path characters
            bad=$(printf '%s' "$p" | tr -d 'A-Za-z0-9._/-')
            [ -z "$bad" ] || return 1
            return 0
            ;;
        *) return 1 ;;
    esac
}

pkg_format=""
pkg_target=""
pkg_label=""
pkg_board=""
pkg_stock_ver=""
pkg_build=""
pkg_date=""
pkg_variant=""
n_total=0
n_changed=0
need_power_cycle=0
need_sgwebd_restart=0
changed_list=""

verify_pkg_dir() {
    pkg=$stage_dir/pkg
    [ -f "$pkg/MANIFEST" ] || { echo "invalid package: MANIFEST missing"; return 1; }
    [ -f "$pkg/FILES.md5" ] || { echo "invalid package: FILES.md5 missing"; return 1; }
    [ -d "$pkg/files" ] || { echo "invalid package: files directory missing"; return 1; }

    # Reject any symlinks inside package
    if [ -n "$(find "$pkg" -type l 2>/dev/null)" ]; then
        echo "invalid package: symlinks are not allowed"
        return 1
    fi

    pkg_format=""
    pkg_target=""
    pkg_label=""
    pkg_board=""
    pkg_stock_ver=""
    pkg_build=""
    pkg_date=""
    pkg_variant=""
    while IFS='=' read -r k v; do
        case "$k" in
            FORMAT)        pkg_format=$v ;;
            TARGET)        pkg_target=$v ;;
            LABEL)         pkg_label=$v ;;
            BOARD)         pkg_board=$v ;;
            STOCK_VERSION) pkg_stock_ver=$v ;;
            BUILD)         pkg_build=$v ;;
            DATE)          pkg_date=$v ;;
            VARIANT)       pkg_variant=$v ;;
        esac
    done < "$pkg/MANIFEST"

    [ "$pkg_format" = "1" ] || { echo "unsupported package format"; return 1; }
    [ -n "$pkg_build" ] || { echo "package BUILD name missing"; return 1; }

    # Strict anti-cross-flash checks (target + board + stock firmware version)
    [ "$pkg_target" = "$cur_target" ] || {
        echo "wrong printer target: package is for $pkg_target, printer is $cur_target"
        return 1
    }
    [ "$pkg_board" = "$cur_board" ] || {
        echo "wrong board revision: package is for $pkg_board, printer is $cur_board"
        return 1
    }
    [ "$pkg_stock_ver" = "$cur_stock_ver" ] || {
        echo "wrong stock firmware version: package is for $pkg_stock_ver, printer is $cur_stock_ver"
        return 1
    }

    n_total=0
    n_changed=0
    need_power_cycle=0
    need_sgwebd_restart=0
    changed_list=""
    max_file_bytes=0
    delta_bytes=0

    while read -r md5 mode rel extra; do
        [ -n "${md5:-}" ] || continue
        [ -z "${extra:-}" ] || { echo "malformed FILES.md5 entry"; return 1; }
        case "$md5" in
            [0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f]) ;;
            *) echo "invalid md5 in manifest"; return 1 ;;
        esac
        case "$mode" in
            644|755) ;;
            *) echo "invalid file mode $mode for $rel"; return 1 ;;
        esac
        valid_relpath "$rel" || { echo "disallowed path in package: $rel"; return 1; }

        src="$pkg/files/$rel"
        [ -f "$src" ] && [ ! -L "$src" ] || { echo "missing file in package: $rel"; return 1; }
        set -- $(md5sum "$src")
        [ "$1" = "$md5" ] || { echo "checksum mismatch for $rel"; return 1; }

        n_total=$((n_total + 1))
        dst="$customer_dir/$rel"
        same=0
        old_sz=0
        if [ -f "$dst" ]; then
            old_sz=$(wc -c < "$dst" | tr -d ' ')
            set -- $(md5sum "$dst")
            [ "$1" = "$md5" ] && same=1
        fi
        if [ "$same" = 0 ]; then
            new_sz=$(wc -c < "$src" | tr -d ' ')
            [ "$new_sz" -gt "$max_file_bytes" ] && max_file_bytes=$new_sz
            if [ "$new_sz" -gt "$old_sz" ]; then
                delta_bytes=$((delta_bytes + new_sz - old_sz))
            fi
            n_changed=$((n_changed + 1))
            if [ -z "$changed_list" ]; then changed_list=$rel; else changed_list="$changed_list,$rel"; fi
            case "$rel" in
                mod/libsgtap.so|app0.sh|mod/hook.sh|mod/sgcam) need_power_cycle=1 ;;
                mod/sgwebd.tcl|mod/machlib.tcl) need_sgwebd_restart=1 ;;
            esac
        fi
    done < "$pkg/FILES.md5"

    [ "$n_total" -gt 0 ] || { echo "package contains no files"; return 1; }

    # Check free space on /customer (need room for delta + largest atomic temp file + 128 KB margin)
    avail_kb=$(df -k "$customer_dir" 2>/dev/null | awk 'NR==2{print $4}')
    case "$avail_kb" in
        ''|*[!0-9]*) ;;
        *)
            need_kb=$(( (delta_bytes + max_file_bytes) / 1024 + 128 ))
            if [ "$avail_kb" -lt "$need_kb" ]; then
                echo "not enough free space on /customer (need ${need_kb} KB, have ${avail_kb} KB)"
                return 1
            fi
            ;;
    esac
}

cmd_info() {
    load_cur_target
    cur_build=""
    [ -r "$build_file" ] && cur_build=$(head -n 1 "$build_file")
    printf 'TARGET=%s\nLABEL=%s\nBOARD=%s\nSTOCK_VERSION=%s\nBUILD=%s\n' \
        "$cur_target" "$cur_label" "$cur_board" "$cur_stock_ver" "$cur_build"
}

cmd_stage() {
    load_cur_target
    check_idle
    b64="$stage_dir/upload.b64"
    tgz="$stage_dir/upload.tar.gz"
    pkg="$stage_dir/pkg"
    [ -f "$b64" ] || { echo "uploaded file missing"; return 1; }
    rm -rf "$pkg" "$tgz"
    mkdir -p "$pkg"
    base64 -d "$b64" > "$tgz" 2>/dev/null || { rm -rf "$pkg" "$tgz"; echo "invalid upload encoding"; return 1; }
    rm -f "$b64"

    # Inspect tar entries before extracting (block path traversal / absolute paths)
    entries=$(gunzip -c "$tgz" 2>/dev/null | tar tf - 2>/dev/null) || {
        rm -rf "$pkg" "$tgz"; echo "not a valid .tar.gz update package"; return 1
    }
    [ -n "$entries" ] || { rm -rf "$pkg" "$tgz"; echo "empty archive"; return 1; }
    bad_entry=$(printf '%s\n' "$entries" | while IFS= read -r e; do
        case "$e" in
            /*|*..*|*\\*) printf '%s\n' "$e"; break ;;
            MANIFEST|FILES.md5|files|files/|files/*) ;;
            *) printf '%s\n' "$e"; break ;;
        esac
    done)
    if [ -n "$bad_entry" ]; then
        rm -rf "$pkg" "$tgz"
        echo "unexpected entry in archive: $bad_entry"
        return 1
    fi

    gunzip -c "$tgz" | (cd "$pkg" && tar xf -) || {
        rm -rf "$pkg" "$tgz"; echo "failed to extract archive"; return 1
    }
    rm -f "$tgz"

    verify_pkg_dir || { rm -rf "$pkg"; return 1; }

    printf 'TARGET=%s\nLABEL=%s\nBOARD=%s\nSTOCK_VERSION=%s\nBUILD=%s\nDATE=%s\nVARIANT=%s\nTOTAL=%s\nCHANGED=%s\nNEED_POWER_CYCLE=%s\nNEED_SGWEBD_RESTART=%s\nFILES=%s\n' \
        "$pkg_target" "$pkg_label" "$pkg_board" "$pkg_stock_ver" "$pkg_build" "$pkg_date" "$pkg_variant" \
        "$n_total" "$n_changed" "$need_power_cycle" "$need_sgwebd_restart" "$changed_list"
}

cmd_apply() {
    load_cur_target
    check_idle
    verify_pkg_dir

    # Back up current /customer/app0.sh and /customer/mod (excluding shadow) before changing anything
    mkdir -p "$bak_dir"
    bak_name="mod_$(date '+%Y%m%d_%H%M%S').tar.gz"
    (cd "$customer_dir" && tar cf - app0.sh mod/www mod/VERSION mod/BUILD mod/TARGET mod/hook.sh mod/sgwebd.tcl mod/libsgtap.so mod/sgcam mod/machlib.tcl mod/machguard.tcl mod/machwatch.sh mod/stock_restore.sh mod/cfw_update.sh 2>/dev/null || true) | gzip -c > "$bak_dir/$bak_name" || true
    # Keep newest 5 backups (BusyBox head has no negative -n)
    count=$(ls -1 "$bak_dir"/mod_*.tar.gz 2>/dev/null | wc -l | tr -d ' ')
    if [ "$count" -gt 5 ]; then
        drop=$((count - 5))
        ls -1 "$bak_dir"/mod_*.tar.gz 2>/dev/null | sort | head -n "$drop" | while IFS= read -r old; do
            [ -n "$old" ] && rm -f "$old"
        done
    fi

    pkg=$stage_dir/pkg
    while read -r md5 mode rel extra; do
        [ -n "${md5:-}" ] || continue
        src="$pkg/files/$rel"
        dst="$customer_dir/$rel"
        if [ -f "$dst" ]; then
            set -- $(md5sum "$dst")
            [ "$1" = "$md5" ] && continue
        fi
        mkdir -p "$(dirname "$dst")"
        tmp="${dst}.cfwnew"
        cp "$src" "$tmp" || { rm -f "$tmp"; echo "write failed for $rel"; return 1; }
        chmod "$mode" "$tmp" || { rm -f "$tmp"; echo "chmod failed for $rel"; return 1; }
        set -- $(md5sum "$tmp")
        if [ "$1" != "$md5" ]; then
            rm -f "$tmp"
            echo "readback checksum mismatch for $rel"
            return 1
        fi
        mv -f "$tmp" "$dst" || { rm -f "$tmp"; echo "replace failed for $rel"; return 1; }
    done < "$pkg/FILES.md5"

    sync
    rm -rf "$stage_dir"
    printf 'APPLIED=%s\nBUILD=%s\nNEED_POWER_CYCLE=%s\nNEED_SGWEBD_RESTART=%s\nBACKUP=%s\n' \
        "$n_changed" "$pkg_build" "$need_power_cycle" "$need_sgwebd_restart" "$bak_name"
}

cmd_clear() {
    rm -rf "$stage_dir"
    echo cleared
}

case "${1:-}" in
    info)  cmd_info ;;
    stage) cmd_stage ;;
    apply) cmd_apply ;;
    clear) cmd_clear ;;
    *) echo "usage: cfw_update.sh info|stage|apply|clear" >&2; exit 2 ;;
esac
