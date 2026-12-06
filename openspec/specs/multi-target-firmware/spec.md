# multi-target-firmware Specification

## Purpose

Defines strict 4-target firmware detection, binary address/signature verification, CPU loop patching, and hardware-revision-aware UV PWM handling across all four Saturn 4 Ultra hardware revisions (`16K Rev A`, `16K Rev B`, `12K Rev A`, `12K Rev B`).

## Requirements

### Requirement: Four-target strict firmware auto-detection
The build system SHALL identify any unpacked stock firmware tree by cross-checking all five identity fields (`chitu` SHA-256, stock image MD5, stock image size, `cbd_board_name`, and `#upgrade_bin_version`) against the four supported targets (`s4u16k_revA` `V1.5.9`, `s4u16k_revB` `V1.5.7B`, `s4u12k_revA` `V1.5.3`, `s4u12k_revB` `V1.5.4B`) and SHALL fail loudly on any mismatch or unrecognized firmware.

#### Scenario: Detect Saturn 4 Ultra 16K Rev B V1.5.7B
- **WHEN** target detection runs on an unpacked `V1.5.7B` (`zhinengpai-3dbs009s`) firmware tree
- **THEN** the system resolves target `s4u16k_revB` with `has_heater=1`, `cpu_patch=1`, `has_aa=1`, `has_multiexpo=1`, `15120x6230` LCD geometry, and `-DSGTAP_TARGET_S4U16K_REVB`

#### Scenario: Detect Saturn 4 Ultra 12K Rev B V1.5.4B
- **WHEN** target detection runs on an unpacked `V1.5.4B` (`zhinengpai-3ds006s`) firmware tree
- **THEN** the system resolves target `s4u12k_revB` with `has_heater=0`, `cpu_patch=1`, `has_aa=1`, `has_multiexpo=1`, `11520x5120` LCD geometry, and `-DSGTAP_TARGET_S4U12K_REVB`

#### Scenario: Reject mismatched or legacy V1.5.3B firmware
- **WHEN** target detection runs on an unpacked `V1.5.3B` tree or any tree with mismatched fields
- **THEN** target detection exits non-zero and reports the mismatched identity fields

### Requirement: Target-specific address and signature verification
Every memory-patching module in `libsgtap.so` SHALL validate its target-specific machine-code signature words against the running `chitu` binary, and the host verification tool SHALL verify 100% of signature words for all four targets against their unpacked stock `chitu` binaries.

#### Scenario: Verify all four targets with check_addrs
- **WHEN** the address verification tool runs against unpacked `s4u16k_revA`, `s4u16k_revB`, `s4u12k_revA`, and `s4u12k_revB` `chitu` binaries
- **THEN** every signature word and ramp instruction across all four targets matches with zero mismatches

#### Scenario: Runtime signature mismatch safety
- **WHEN** a `libsgtap.so` module detects a signature word mismatch at startup
- **THEN** that module disables itself cleanly without patching memory

### Requirement: Hardware-revision-aware UV PWM duty monitoring
On hardware revisions whose UV LED is routed through FPGA PWM (`s4u12k_revB` and `s4u16k_revB`, `hw_id=4`), the display module SHALL read live UV PWM duty via `chitu`'s internal PWM getter for `SG_PWM_UV_CH` rather than SoC `pwm0` sysfs.

#### Scenario: Read UV PWM duty on 16K Rev B
- **WHEN** `libsgtap.so` built for `s4u16k_revB` queries live UV PWM duty while display signatures are valid
- **THEN** it invokes `chitu`'s `pwm_get` with channel `SG_PWM_UV_CH` (`0`) and does not read `/sys/class/pwm/pwmchip0/pwm0/duty_cycle`

### Requirement: Strict SHA-256 CPU busy-loop patching for all four targets
The CPU patcher SHALL accept the exact stock `chitu` SHA-256 of all four supported targets (`V1.5.9`, `V1.5.7B`, `V1.5.3`, `V1.5.4B`), patch the three busy loops and low-resin resume handler at each target's verified addresses, and refuse any unrecognized or already-patched binary.

#### Scenario: Patch 16K Rev B V1.5.7B and 12K Rev B V1.5.4B chitu
- **WHEN** the CPU patcher runs on stock `V1.5.7B` or `V1.5.4B` `chitu`
- **THEN** it verifies the stock SHA-256, ELF `PT_LOAD` header, and original instructions, and writes the patched `chitu` cleanly
