# Olaf documentation

[Interactive demos](https://jorensix.github.io/Olaf/) · [C API](https://jorensix.github.io/Olaf/doxygen/)

## Start here

- [Getting started](source/getting-started.md)
- [Store and query audio](source/cli.md)
- [Configure Olaf](source/configuration.md)
- [Olaf v4 fingerprinting algorithms](source/olaf-v4.md)

## Platforms and services

- [Olaf in the browser](source/browser.md)
- [Python wrapper](source/python-wrapper.md)
- [Embedded Olaf](source/embedded-esp32.md)
- [Docker](source/docker.md)
- [REST API and load balancer](source/rest.md)
- [OLAF on Windows](source/windows-notes.md)

## Development

- [Tests and benchmarks](source/testing.md)
- [Testing Olaf with Zig](source/testing-with-zig.md)
- [Limitations and further reading](source/research.md)

## Preview the website

Install Zig 0.17.1, Python 3, Pandoc and Doxygen. Run `just docs` from the repository root, then `python3 -m http.server 8000 --directory docs`. Open [localhost](http://localhost:8000/).
