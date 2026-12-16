# Browser demos

Open the [demo panel](https://jorensix.github.io/Olaf/) in a modern browser.
The audio stays on your device.

- **Microphone match** listens for the compiled reference. Allow microphone access.
- **Live spectrogram** shows peaks from your microphone, a local file or the test excerpt.
- **Sample match** runs the known excerpt and a noise control.
- **Resampler test** compares the measured and expected sample rate ratios.

## Fingerprint inspector

Use WebGL2. Drop a reference and one or more excerpts. Change the reference or switch among the five desktop presets from the toolbar. Olaf analyzes the files in WebAssembly in a worker and keeps the audio in the browser.

The spectra share the available height and use the full width of the window. Select **Focus** or press **F** to hide the toolbar and timeline. Press **F** again to restore them. If the stack is too tall to read at once, scroll between tracks using the track headers or swipe vertically on a touchscreen.

Drag to pan, scroll to zoom, or use the timeline controls. Click the plot to seek and use Play on a track to hear that source. Cyan points and connections support the displayed match. Hover a point to highlight its counterparts and see its source time and frequency in the bottom bar. Click it to pin the highlight. On a focused plot, use the arrow keys to browse visible points, Enter to pin, and Escape to clear.

Matched tracks share reference time. Unaligned tracks show their source times, and the colored bar above a matched spectrum marks the supporting query interval. Robust mode estimates both tempo and pitch factors. The frequency axis always shows the original frequencies, so a pitch shift remains visible. The inspector handles up to eight files, with ten minutes per file and twenty minutes of audio per session.

[Build the browser demos](webassembly.md)
