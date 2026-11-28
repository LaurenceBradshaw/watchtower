# Changelog

Watchtower follows [Semantic Versioning](https://semver.org). From 1.0.0:

- **Source compatibility** holds across every 1.x release.
- **ABI compatibility** holds across patch releases of the same minor version. Each minor version has its own soname.
- **Deprecation.** Anything to be removed is marked `[[deprecated]]` for at least one minor release, and removed only in the next major release. Both steps are listed here.
- **The text reporter's format** may change in a minor release. Programs should read `watchtower::json`, whose schema is versioned.

This file starts at 1.0.0. Earlier changes are in the git history, and the specification's own changes are at the end of [docs/watchtower.md](docs/watchtower.md).

## [Unreleased]

## 1.0.0 - 2026-11-28

First stable release.
