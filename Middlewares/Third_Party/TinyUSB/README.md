TinyUSB, https://github.com/hathach/tinyusb, commit fcbfb48ea8a3d46a0927d73b25bb93aad926d7de (MIT licence, see LICENSE).
Only the files needed for the USB audio + MIDI device are included, unmodified except for one change in src/class/audio/audio_device.c
(audiod_fb_send): at full speed the feedback is sent as 10.14, as Apple hosts expect it
(see https://github.com/hathach/tinyusb/issues/4264).
