# Changelog

Status: living. What changed, by version, for a reader who is not Sub0Squad. The entries themselves have one home:
[docs/INTEGRATION.md](docs/INTEGRATION.md), where each change is recorded in the change that makes it. This page is the
version index over those entries; it copies none of them. When a tag is cut, the breaking entries move under that tag's
heading here and the rest become one-line entries here, and INTEGRATION's "Unreleased" section starts again empty.

## Unreleased

Changes on `main` since v0.5.0, not yet in a tag: [docs/INTEGRATION.md](docs/INTEGRATION.md), "Unreleased / since v0.5.0"
(breaking entries first, then additive). A production consumer pins a tag; development follows `main`
([docs/INTEGRATION.md](docs/INTEGRATION.md), "How Sub0Squad consumes the library").

## v0.5.0

A breaking tag. What a consumer changes when taking it: [docs/INTEGRATION.md](docs/INTEGRATION.md),
"v0.5.0 breaking (what Sub0Squad changes when it takes the next tag)" — the `std::expected` reply API, item keys,
the GCC 14 floor, the snapshot format, and the removed symbols and options listed there.

## v0.4.0 and earlier

No changelog was kept. The tags hold the documents as they were ([docs/DECISIONS.md](docs/DECISIONS.md) says the same
of v0.3.0 and v0.4.0); `git log` between tags is the record.
