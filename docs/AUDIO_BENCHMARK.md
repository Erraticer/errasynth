# Audio benchmark

Build the Release targets ErraAudioBenchmark and ErraReliabilityTest in the same CMake tree as ErraSynth. Run the reliability probe first. Run ErraAudioBenchmark --full and redirect stdout to CSV. Stderr reports the median of 101 offline analyses and a hash of the JSON for a fixed two-second stereo signal. Run with the source checkout available for the factory WASM assets.

The default run covers 48 kHz, six block sizes (32 through 1024) and one or eight sustained MIDI notes. The full run crosses all six sizes with 44.1, 48 and 96 kHz and 1, 8, 16 and 32 requested notes. Voice limits in the patch still apply. Both runs also measure 4, 8 and 16 serial instances and separate one- and four-module cases at 48 kHz, 128 frames, eight notes. Module order is lofi_tape, color_machine, duck_shape, glitch_crush. Loading, note-on and 64 warmup blocks precede each 512-block measurement.

- mean_us, p99_us and max_us measure elapsed time for one block across all instances, including buffer clearing.
- budget_pct divides the mean by the duration of a block. late counts blocks over that duration. These are offline serial measurements without DAW scheduling, an audio device or an editor. They cannot establish actual dropouts or system-wide CPU use.
- last_instance_mean_rms averages left-channel RMS over the measured blocks for the final instance. A silent or non-finite result fails the run. It is a smoke check, not a null test.
- process_private_kib samples Windows private bytes once before releasing the instances. It includes the runtime and allocator caches. Other platforms return -1.

Compare identical builds and machine settings, alternate versions, and avoid compiling while timing. A single run is useful for finding candidates to profile. Repeated trials and a real host session are needed for release thresholds. Do not compare the offline analysis time with the audio callback deadline.

Use --modules for three passes of the empty rack, four individual factory modules
in rotated order, and the complete chain. Each row measures 1024 blocks at
48 kHz, 128 frames, eight requested notes. Compare medians by module_name.
These timings include the synth and module hosting, not just the DSP kernel.
