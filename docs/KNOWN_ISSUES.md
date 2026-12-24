# Known issues

Issues of the stock LXR-02 firmware that OpenElixir-02 knowingly keeps. The
IDs refer to the firmware review by jhw in
[erica-synths/lxr-desktop-app#3](https://github.com/erica-synths/lxr-desktop-app/issues/3).

## Kept on purpose (stock sound)

- **S-B6: internal shuffle also shuffles the MIDI and analog clock outputs.** The clock outputs come
  from the same shuffled 96 ppq ticks as the steps, so a device synced to the clock outputs follows
  the shuffle. Kept as in the stock firmware (decision 2026-10-26).
