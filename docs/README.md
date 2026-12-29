# Olaf documentation

Olaf finds a recording and the position of a short excerpt within it.
[Try the browser demos](https://jorensix.github.io/Olaf/) or [make your first match](source/getting-started.md).

## Portable music libraries

- **Tutorial** — [Move your first recording without reindexing](source/portable-tutorial.md)
- **How-to guide** — [Copy a Sven index to another computer](source/portable-transfer.md)
- **Reference** — [Music directory settings](source/configuration.md#portable-music-directories), [sync and deletion](source/cli.md#remove-data), [REST paths](source/rest.md#portable-paths-across-computers)
- **Explanation** — [How Olaf identifies a recording across computers](source/portable-paths.md)

## Use Olaf

- [Install Olaf and recognize an excerpt](source/getting-started.md)
- [Index, search and deduplicate recordings](source/cli.md)
- [Choose a fingerprinting preset](source/olaf-v4.md)
- [Configure a preset and the index](source/configuration.md)
- [Try the browser demos](source/browser.md)
- [Run a REST server or load balancer](source/rest.md)
- [Compare recordings and monitor a microphone in the REST browser interface](source/rest.md#browser-interface)
- [Run Olaf in Docker](source/docker.md)

## Understand Olaf

- [How acoustic fingerprinting works](source/introduction.md)
- [How `olaf`, `robust` and `sven` differ](source/introduction.md#three-ways-to-recognize-a-recording)
- [Limitations, ideas and further reading](source/research.md)

## Develop with Olaf

- [Build from source](source/build.md)
- [Extract features in C](source/c-api.md) · [C API reference](https://jorensix.github.io/Olaf/doxygen/)
- [Python wrapper](source/python-wrapper.md)
- [WebAssembly](source/webassembly.md)
- [Embedded systems and ESP32](source/embedded-esp32.md)
- [Testing and evaluation](source/testing.md)
