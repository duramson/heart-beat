# legacy/ — first nRF52840 firmware generation (reference only)

This directory holds the **original nRF52840/Zephyr (nRF Connect SDK) version**
of Heart.beat(); — the state before the project moved to the ESP32-C6 and before
the pulse engine was split into the portable `heart_core`. It is kept for
reference and is **not built anymore**.

- `src/main.c` — monolithic v1.0 firmware (BLE HRS client via `bt_hrs_client`,
  pulse engine, SK6812 output in one file). The pulse engine here is an older
  copy; the authoritative implementation lives in
  [`firmware-c6/main/heart_core.c`](../firmware-c6/main/heart_core.c).
  Its BLE scaffolding (scan filter → GATT discovery manager → HRS client)
  follows the pattern of the nRF Connect SDK samples by Nordic Semiconductor
  and only builds against that SDK.
- `CMakeLists.txt`, `prj.conf`, `app.overlay` — the matching NCS build files.
- `HEARTBEAT_CONTEXT.md` — original hardware/project handoff notes.
  ⚠️ **Known error:** the LED chain table in there describes a snake layout;
  the real board is a progressive left-to-right scan per row. The
  `cell_col`/`cell_row` tables in `heart_core.c` are authoritative.

The current nRF52840 port (second attempt, reusing the portable core) lives in
[`firmware-nrf/`](../firmware-nrf/).
