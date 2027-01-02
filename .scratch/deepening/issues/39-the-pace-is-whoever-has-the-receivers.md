# 39 - The pace is whoever has the receiver's

Status: resolved

## What to build

While WiFi is listened to a spectrum is taken only every 65 ms, because its blocks
last 6.5. The flag for that stayed on under a calibration, whose blocks last 65.5:
any that came half a millisecond early was not measured. On the B210, a GSM
calibration took 302 and 301 readings in 20 s over the Scope, and 171 and 168
over the WiFi tab.

`process_block()`, the serve loop's wait and its accounting each asked for LTE or
WiFi by name, each a different pair.

## Comments

Done in 0.99.2: `decode_view_pace()`, a column of the same table. WiFi's
is asked for as long as the receiver is at WiFi's rate.

- The first version asked nothing under any calibration. One just opened has not
  moved the receiver, and a spectrum of every 6.5 ms block took 7.0 ms a pass.
- It asks every row and not the view that is up, because a scripted run has no tab
  and borrows LTE's rate all the same.
- On the B210 afterwards: 301 readings over the Scope and 293 over WiFi, which has
  the rate to change first.
