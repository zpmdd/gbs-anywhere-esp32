# Reading a Linea Mini R shot

[Overview](../README.md) · [Screen gallery](GALLERY.md) · [Board selection](DEVICE_PROFILES.md) · [S31 observations](MOSAICO.md#mini-r-shot-observation)

The integrated firmware listens to the machine's Group 1 events over the existing authenticated Bluetooth connection. It leaves the Brew-by-Weight scale paired to the machine. The observer cannot start or stop a shot, send a tare or change a target. It adds no Cloud polling.

## Before grinding

1. Keep the ESP within Bluetooth range of the machine. Allow time for the normal machine connection and sign-in. Run one grinder client and one observer.
2. Look beside the machine icon and read the home heading. Time sync, Cloud recovery, a current job or a result may take priority over the idle message.
3. For grams and flow, check that **the machine itself** sees its scale. Use a normal coffee extraction. Avoid empty tests with the scale connected so the machine can keep learning from real cups.

| Home heading | Meaning | What to check |
| --- | --- | --- |
| Normal ready or waiting message, green Bluetooth icon | The machine accepted the subscription. | Confirm the target and scale on the machine. |
| 萃取订阅中 | The subscription is pending or retrying. | Wait before grinding if you want a full trace. |
| 萃取订阅失败 | All attempts on this connection failed. | Check the connection and wait for a new subscription after reconnecting. |
| 蓝牙未连接 or 蓝牙状态未知 | Bluetooth is disconnected or the status is stale. | Check range, the selected machine and its pairing. Cloud connectivity alone cannot provide live samples. |

## Reading the dial

| Extracting | Valve closed | Final reading |
| :---: | :---: | :---: |
| ![Live flow, time and grams](images/s31-shot-running.png) | ![Frozen timer while waiting for final mass](images/s31-shot-settling.png) | ![Peak flow and settled mass](images/s31-shot-done.png) |

*Simulator examples with synthetic measurements. The five display profiles adapt the layout to their screen. Integrated headless exposes events on the LAN.*

- **g/s** estimates the rate of change of up to three reported mass readings. At completion it shows the peak. The chart plots **grams against seconds**. It is not a pressure or pump-flow measurement.
- **Time** comes from the machine. The display advances at most 1.1 seconds between reports and freezes on valve-off. Settling can take several seconds. The final message supplies a separate weight marker.
- **Dashed guides** show the machine dose or the grinder job's weight target, and the job's target duration. Unknown guides are omitted. A missing measurement stays blank. Targets never count as actual grams.
- **Tare** gates early weights. During the first 3.5 seconds the chart waits for zero. If zero is missed, a plausible later reading can start the trace. No artificial starting point is added.
- **Short rinses** usually stay off the screen. The first start in a new grinder job opens immediately. Manual or repeated starts need an ongoing update at five machine seconds. A longer rinse or a rinse at the beginning of a new job can still appear.

The screen returns to the previous page five seconds after completion. A lost link, a flush report or an interrupted stream can dismiss it earlier. The grinder receipt is separate. It still depends on matching the Cloud result to the job and receiving an acknowledgement.

## Headless and diagnostics

Use the existing authenticated LAN API. Start at `GET /diagnostics/ble/shots?after=0`. Check `state=subscribed`. Pass the last returned `seq` as `after` for the next page, up to the snapshot's `last`. Each page holds up to 24 records. The 1,024-record RAM buffer is lost on shutdown or deep sleep. Check `oldest`, `dropped` and link changes before interpreting gaps.

The first notification can replay a baseline. A fresh start is required. Cloud history may still show the previous cup during extraction. Keep captures, identifiers and credentials private. See the [field notes](MOSAICO.md#mini-r-shot-observation) for event names and timing.

## Evidence and limits

A Mini R and machine-paired scale reported live seconds and grams on S31. One observed cup finished at **30.123 s and 34.2 g** with a matching receipt. That run exposed a pre-tare point and a short cleaning cycle. The updated filters passed offline replay. Repeating a normal cup on the corrected builds, testing S3 hardware and checking other machine or firmware versions remain open. See [build evidence](PROGRESS.md).
