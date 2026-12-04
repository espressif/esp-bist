# Host Diagnostics fail-closed validation (ESP-IDF)

Proves that a misbehaving HP host is caught by the LP companion and that the
chip resets. This is a test app, not an example — start from
[`samples/idf`](../../../samples/idf) if you want to see how Host Diagnostics is
integrated.

## What makes it fail

The ESP-BIST library is built exactly as a product would build it. There are no
test hooks in `src/bist/`; the fault comes from this app.

| Config | Fault |
|--------|-------|
| `sdkconfig.ci.hd_key_mismatch` | `main/CMakeLists.txt` compiles the HP-side library with `BIST_HD_CHALLENGE_KEY=0x5A5A5A5A`. The ULP sub-project keeps `CONFIG_ESP_BIST_HD_CHALLENGE_KEY`, so the production answer path computes a value the companion rejects on every round. |
| `sdkconfig.ci.hd_starved_agent` | The agent is demoted to priority 23 (below the product default of 24) so that `app_main()`, which raises itself to `configMAX_PRIORITIES - 1` (24), strictly outranks it and busy-waits for 500 ms. The agent is never scheduled and no `ANSWER` reaches the companion before the window closes. The agent task is unpinned, so on a multi-core target every other HP core is held by an equally high-priority task for the same 500 ms. |
| `sdkconfig.ci.hd_skip_checkpoint` | The host answers Q&A challenges correctly, but never calls `bist_hd_checkpoint_reached()`, forcing the companion's checkpoint deadline audit to trigger safe state. |
| `sdkconfig.ci.hd_host_sw_reset` | Disables `CONFIG_ESP_BIST_HD_LOCK_LP_MEM_PMP` (`=n`) and calls `esp_restart()` (`SW_CPU`) after supervision is armed so `init_disable_rtc_wdt` actually disarms `LP_WDT`; the LP companion recovers via its `2 * WDT_TIMEOUT_US` re-arm check and escalates into a full system reset. |
| `sdkconfig.ci.hd_lp_lockdown` | Keeps `CONFIG_ESP_BIST_HD_LOCK_LP_MEM_PMP=y` (default) on ESP32-C5 and ESP32-P4, probes every active hardware FFI barrier (PMP load/store faults over `LP_WDT` and companion LP SRAM across all HP cores, companion-owned `HP2LP_PERI_PMS` self-lock on ESP32-P4, and `LP_APM0` lock bits on ESP32-C5), logs `test_HD_lp_lockdown:PASS`, and attempts an unguarded LP tamper/stall that forces an `LP_WDT` system reset (ESP32-C6 excluded). |

All variants reach the same end state: the LP companion forces a full `LP_WDT`
system reset. One fault option must be selected — the
build fails with an `#error` otherwise, since an app that behaves correctly
proves nothing here.

## Building and running

The ULP linker patch is the same one the sample needs:

```bash
cd $IDF_PATH && git apply <esp-bist>/samples/idf/patches/idf_ulp_linker.patch
```

Then, from this directory:

```bash
idf.py -B build_hd_key_mismatch \
    -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.ci.hd_key_mismatch" \
    set-target esp32c6
idf.py -B build_hd_key_mismatch build

pytest pytest_device_hd_idf.py --target=esp32c6
```

Expected UART sequence, ending in the reset:

```
test_HD_agent_ready:PASS
test_BIST_postboot:PASS
test_HD_safe_dma_pool:PASS
test_HD_fail_closed_armed:PASS
...
rst:0x10 (LP_WDT_SYS),boot:...   # full HP + LP/RTC watchdog reset
```

`test_HD_fail_closed_armed` matters: the companion reports one runtime
`LP_STATUS` before its first challenge, so this marker confirms supervision was
live *before* the fault landed. Without it, a reset from an unrelated boot
failure would look like a pass.
