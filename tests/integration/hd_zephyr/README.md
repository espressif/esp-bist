# Host Diagnostics validation (Zephyr)

Twister test app for the LP companion's supervision of a Zephyr HP host. This is
where the assertions live — start from
[`samples/zephyr`](../../../samples/zephyr) if you want to see how Host
Supervision is integrated.

Like the sample, it is a sysbuild project: the HP image under `src/` is the
default image and the LP companion under `remote/` is added by `sysbuild.cmake`.
The LP image is identical to the sample's, because the companion is the element
under test and must be built exactly as a product would build it.

## Scenarios

| Twister test | Harness | What it establishes |
|---|---|---|
| `bist.hd.selftest` | ztest | A well-behaved host passes: post-boot and runtime bitmasks are complete and the companion keeps issuing challenges for every round |
| `bist.hd.reset_cause` | ztest, `expect_reboot` | Starving the agent resets the host, and `hwinfo` names the cause as a watchdog rather than a panic |
| `bist.hd.key_mismatch` | console | A host built with `CONFIG_ESP_BIST_HD_CHALLENGE_KEY=0x5A5A5A5A` (HP image only) answers wrongly every round and is reset |
| `bist.hd.starved_agent` | console | Same starvation as `reset_cause`, observed black-box with no help from the firmware under test |
| `bist.hd.skip_checkpoint` | console | Host answers Q&A challenges correctly but never reports checkpoints; the companion's checkpoint deadline alone forces a reset |
| `bist.hd.lp_lockdown` | console | Probes PMP `LP_WDT` and companion LP SRAM deny (C5/P4), companion-owned `HP2LP_PERI_PMS` self-lock (P4), and `LP_APM0` region + REE0 master locks (C5), logs `test_HD_lp_lockdown:PASS`, then executes an unguarded LP tamper/stall that resets the SoC (ESP32-C6 excluded) |

There are no test hooks in `src/bist/`; a fail-closed build and a product build
differ only in this app's code and Kconfig.

`bist.hd.reset_cause` inspects `hwinfo_get_reset_cause()` to tell the armed boot
from the post-reset boot: the initial non-watchdog boot arms starvation, while
the subsequent boot observes `RESET_WATCHDOG`. That is also why it cannot use the
key mismatch: a build-time key is wrong on every boot, so there would be no
"armed once" state to observe.

## Running

```bash
west twister -p esp32c6_devkitc/esp32c6/hpcore \
    -T tests/integration/hd_zephyr \
    --device-testing --device-serial /dev/ttyUSB0 --west-runner esp32
```
