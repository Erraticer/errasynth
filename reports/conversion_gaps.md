# Conversion gaps across the preset libraries

Produced by `tools/scan_conversion_gaps.py`: each preset is imported through
the running plugin and the converter's own notes are counted.  A *note* is the
converter saying it substituted or dropped something; `dropped` is a parameter
name Vital has no home for, which is always a bug worth reading.


## Serum 2

626 presets imported, 0 failed.

| note | kind | presets | example |
|---|---|---|---|
| modulations from Serum | unsupported | 3691 | `Factory/Arp/ARP - Aardvark.SerumPreset` |
| Serum 2 macros | unsupported | 555 | `Factory/Arp/ARP - Acid101.SerumPreset` |
| delay filter width | approximation | 328 | `Factory/Arp/ARP - Aardvark.SerumPreset` |
| aux source 'Macro | approximation | 300 | `Factory/Arp/ARP - Pizz Orch Arp.SerumPreset` |
| resource-conflict: EQ high | note | 226 | `Factory/Arp/ARP - Blossom Tree Sprites.SerumPreset` |
| reverb WIDTH dropped | unsupported | 191 | `Factory/Arp/ARP - Cascading Etheric Paths.SerumPreset` |
| Serum 2 sub | conflict | 184 | `Factory/Arp/ARP - Bell Arperium.SerumPreset` |
| FX bus 1 | unsupported | 169 | `Factory/Arp/ARP - Fun ElectroAcoustic Jam.SerumPreset` |
| Serum 2 LFOs | unsupported | 149 | `Factory/Arp/ARP - Opus Arpeggio.SerumPreset` |
| modulation destination WTOsc.kParamWarp2 | unsupported | 141 | `Factory/Arp/ARP - Bell Arperium.SerumPreset` |
| oscillator 1 second | conflict | 134 | `Factory/Arp/ARP - Bell Arperium.SerumPreset` |
| reverb Vintage extra | unsupported | 128 | `Factory/Arp/ARP - Altar.SerumPreset` |
| oscillator 1 uses | unsupported | 126 | `Factory/Arp/ARP - Fun ElectroAcoustic Jam.SerumPreset` |
| distortion filter Q | approximation | 122 | `Factory/Arp/ARP - Altar.SerumPreset` |
| oscillator 1 warp | approximation | 122 | `Factory/Arp/ARP - Legend Epix.SerumPreset` |
| modulation destination VoiceFilter.kParamLevelOut | unsupported | 116 | `Factory/Arp/ARP - Bell Arperium.SerumPreset` |
| resource-conflict: second Comp | note | 114 | `Factory/Arp/ARP - Opus Arpeggio.SerumPreset` |
| oscillator 3 uses | unsupported | 113 | `Factory/Arp/ARP - Fun ElectroAcoustic Jam.SerumPreset` |
| Serum 2 modulation | unknown | 107 | `Factory/Arp/ARP - Altar.SerumPreset` |
| FX bus 2 | unsupported | 104 | `Factory/Arp/ARP - Cascading Etheric Paths.SerumPreset` |
| resource-conflict: EQ low | note | 99 | `Factory/Arp/ARP - Fun ElectroAcoustic Jam.SerumPreset` |
| Bode frequency shifter | unsupported | 98 | `Factory/Arp/ARP - Aardvark.SerumPreset` |
| Serum reverb type | approximation | 97 | `Factory/Arp/ARP - Altar.SerumPreset` |
| oscillator 2 warp | approximation | 96 | `Factory/Arp/ARP - Opus Arpeggio.SerumPreset` |
| modulation destination LFOPointModBus.kParamValue | unsupported | 96 | `Factory/Bass/808/808 - Decomposed.SerumPreset` |
| Hyper (4 voices, | approximation | 93 | `Factory/Arp/ARP - Acid101.SerumPreset` |
| noise oscillator dropped | approximation | 90 | `Factory/Arp/ARP - Aardvark.SerumPreset` |
| modulation destination FXEQ.kParamGain2 | unsupported | 90 | `Factory/Arp/ARP - Fun ElectroAcoustic Jam.SerumPreset` |
| Convolve input trim | unsupported | 88 | `Factory/Arp/ARP - Kalimba Arps.SerumPreset` |
| resource-conflict: second Filter | note | 85 | `Factory/Bass/808/808 - Straight.SerumPreset` |

### Referenced .wav files not found (1 distinct)

| file | presets |
|---|---|
| `XFMellostrings G3.flac` | 1 |

