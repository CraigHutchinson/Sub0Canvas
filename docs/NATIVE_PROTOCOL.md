# Native block-table protocol

Status: built (the `sub0canvas_protocol` target and the S0NATIVE frame); the WebAssembly viewer below is a proving ground, opt-in.

The native path projects one scoped, immutable Canvas replay for a local C++ consumer. The current Web viewer loads [JSON bundles](BACKBONE.md#git-replay-and-frontends). Tools can still read the portable S0BLOCK1 table. In-process clients that already hold a replay may use its typed blocks directly.

## Frame and records

The generic C++23 target **sub0canvas_protocol** reads and writes byte spans. Its explicit layout metadata and framing adapt Sub0Pub at revision 504d772ecd8da6f22a22a26dd78ae3cb61c97868 under the [MIT licence](../protocol/LICENSE).

A frame is at most 64 MiB including its 32-byte header. Version 1 supports little-endian hosts with eight-bit bytes. The header comprises these fields, all little-endian.

| Offset | Field |
|---:|---|
| 0 | Eight ASCII bytes S0NATIVE |
| 8 | Frame version, u16, 1 |
| 10 | Message kind, u16, 1 for a Canvas block table |
| 12 | Schema version, u16, 1 for this table |
| 14 | Reserved u16, zero |
| 16 | Payload length, u64 |
| 24 | Layout fingerprint, u64 |

The payload has a table record, then the unknown-object records, block records and the string arena. Record fields are u32 in the documented order.

| Record | Fields |
|---|---|
| Table, 36 B | Requested revision reference, indexed revision reference, ordinal, flags, unknown count, block count, arena length |
| Unknown object, 16 B | Revision reference, path reference |
| Block, 40 B | ID reference, path reference, name reference, signature reference, first and last source line |

A reference comprises an offset relative to the arena and a byte length. Adjacent blocks from the same file reuse its path reference. Lines are one-based and inclusive. Bit 0 of flags means history was cut. Other bits are reserved. Metadata includes record size, alignment, each field's stable ID, offset and unsigned integer width, and each declared padding range. The compile-time check requires complete, non-overlapping byte coverage. The header records a combined 64-bit FNV-1a layout fingerprint.

Padding is allowed where covered by metadata. Writers copy fully initialized fixed records directly. For a record with implicit padding, the writer zeroes its destination and copies the registered fields. The reader checks padding before loading a record. It copies into a typed local, so frames may begin at unaligned addresses. The current Canvas records have no implicit padding.

## C++26 reflection investigation

C++26 reflection can enumerate a record's direct members and inspect their types, byte and bit offsets, sizes and alignments at compile time.
For our unsigned integer records, a verifier can match every member to its existing field ID, derive interior and tail padding from the occupied
ranges, and compare the resulting descriptor with the C++23 declaration. It can reject a missing field, a type outside the wire allowlist, a bit-field,
a base or overlapping fields before a build can emit a frame. [WG21 P2996R13](https://www.open-std.org/jtc1/sc22/wg21/docs/papers/2025/p2996r13.html)

Keep wire IDs, message versions and field meaning explicit. For example, interchanging two u32 fields can preserve their widths while changing their
meaning. Match IDs to declared members and feed the verified offsets, widths and padding ranges into the existing fingerprint in its v1 order.
C++26 annotations could carry these IDs in a future all-C++26 build. Declaring the ID once in the current C++23 registration keeps both toolchains
on one schema during the transition. [WG21 P3394R4](https://www.open-std.org/jtc1/sc22/wg21/docs/papers/2025/p3394r4.html)

Reflection reports the layout chosen by the compiling implementation. Wire compatibility still depends on the frame, version, byte order,
canonical padding and matching descriptors. Durable storage additionally needs a versioned format and a migration policy. Keep the unaligned
`memcpy` reader and field-level validation for received bytes. The same checks also apply to frames read back from a file.
[C++ working draft, layout queries](https://eel.is/c++draft/meta.reflection.layout)

**Build integration.** Configure with `-DSUB0CANVAS_VERIFY_REFLECTION=ON` using CMake 3.25 or newer and a reflection-capable toolchain. The configure probe
compiles actual layout queries. The verifier compiles as C++26 against the same declarations as the C++23 codec and checks all three Canvas
records, a padded fixture, and deliberately incorrect registrations. Its compile-time assertions run when building the library or
`Sub0Canvas_Bench`. GCC uses `-freflection` by default. Override compiler switches through `SUB0CANVAS_REFLECTION_FLAGS`.

With tests enabled, CTest builds a second peer in C++26 from the same codec sources. Both peers write identical frames and read each other's
output. Sub0Perf also pins both 32-bit halves of the v1 fingerprint, so the existing benchmark rejects a wire change even if the encoded length
stays the same. The default build keeps reflection off and keeps the library and public headers on C++23.

**Toolchain evidence.** GCC documents reflection in GCC 16 with `-std=c++26 -freflection`. The installed GCC 15.2 rejects `-freflection`, and
the installed Clang 21.1.8 plus standard library cannot find `<meta>` in C++26 mode. The C++23 padded fixture produced the same fingerprint
(`7ffc62bec6b52fe6`) and bytes (`09 00 00 00 54 00 00 00`) with both installed compilers on Linux x86-64. That proves this layout agrees on
this host. GCC 15.2 also built a C++26-mode peer without reflection. It exchanged byte-identical frames with the C++23 peer in both directions.
[GCC C++ standards support](https://gcc.gnu.org/projects/cxx-status.html)

**Run, 2026-11-30:** GCC 16.2.0 (WinLibs, Windows x86-64) with `-freflection`. The probe and the verifier each needed one correction first: a bare
`== ^^unsigned &&` parses as a reference type, and GCC refuses `^^` on `std::uint8_t`, which libstdc++ brings in by a using-declaration. Every compile-time
assertion then held, the rejected layouts included; the C++23 and C++26 peers wrote and read the same frames, and one `--blocks-native` frame hashed the same as
the default build's. The option is off by default and no hosted job turns it on, so run it by hand after a change to `protocol/` or the wire records.

## WebAssembly viewer proving ground

The HTTP-served viewer has an opt-in, read-only outline at `/wasm/outline.html`. It reads a Git-generated block table with the same C++23
validator and indexed reader as the native client. The Wasm build links only the reader and frame code. The main viewer opens JSON snapshots
from disk or HTTP.

WebAssembly numeric loads and stores are little-endian, but the C++ layout is selected by the wasm toolchain. The reader requires the normal v1
fingerprint match. The host reflection verifier still runs separately. [WebAssembly core specification](https://webassembly.github.io/spec/core/syntax/instructions.html)

The C ABI provides input allocation, validation, windows of up to 128 rows, and release. It returns numeric coordinates and byte offsets in the
module's frame. JavaScript takes fresh views after allocation, copies the input once into Wasm memory, and converts only the selected window to
strings. The route lazily loads the module, and the local server publishes it as `application/wasm`. With a same-origin `bundle` query parameter, a
missing module or rejected frame redirects to the JSON viewer. The page also links to the regular viewer.
[Emscripten memory and JavaScript interop](https://emscripten.org/docs/porting/connecting_cpp_and_javascript/Interacting-with-code.html)

### Build, test and measure

Use Emscripten 7.0.1 and an existing native build. The generated module, binary fixtures and timing records live in ignored `out/wasm`.

```sh
cmake --preset default -DSUB0CANVAS_WASM_COMPILER=/absolute/path/to/em++
cmake --build --preset default
ctest --preset full
cmake --build --preset default --target Sub0Canvas_Wasm_bench
GECKODRIVER=/path/to/geckodriver FIREFOX=/path/to/firefox node wasm/browser.mjs
```

The CTest viewer suite compares every row of the pinned Sub0Canvas Git fixture and the one- and 4,800-row synthetic Git fixtures with native and
JavaScript readers. It checks UTF-8 paths, truncated frames, a mismatched fingerprint, invalid windows and memory growth. The parity test runs
when the Wasm artifact is present. The local browser harness uses the K0 input-to-paint method. It checks paging, retained selection and JSON
fallback for missing or incompatible frames. It writes startup and paging samples to `out/wasm/browser-timing.json`. Sub0Perf gates the shared
C++ codec and its existing metrics. The Node decoder comparison and browser timings are reports for this experiment.

### JSON, JavaScript binary and Wasm shootout

All three arms display the same 128-row outline. The JSON is the native C++ reader's exact projection of each Git frame, including signatures
and revision metadata. JSON parses and validates the full table. Both binary readers validate the full table and decode strings for the requested
window. Wasm's total includes the input copy. The 20,000-row fixture spans 160 files. These results cover the outline experiment on Linux x86-64,
not the entire static viewer or a remote connection.

| Rows | JSON / binary payload | JSON / binary gzip | Node p50 decode and window in ms, JSON / JS binary / Wasm |
|---:|---:|---:|---:|
| 1 | 284 / 244 B | 214 / 187 B | 0.0018 / 0.0026 / 0.0023 |
| 4,800 | 643 / 429 kB | 109 / 124 kB | 1.02 / 0.078 / 0.068 |
| 20,000 | 2,946 / 1,832 kB | 410 / 495 kB | 4.64 / 0.158 / 0.150 |

Node 26 kept 300 alternating samples for each fixture. Gzip sizes are measured separately. The loopback server sent raw bytes. Wasm adds
8,539 bytes of code and 7,301 bytes of loader on first use, with 16 MiB of linear-memory capacity in these fixtures.

| Rows | Firefox first paint JSON p50 / p95 | JS binary p50 / p95 | Wasm p50 / p95 |
|---:|---:|---:|---:|
| 1 | 16 / 27 ms | 16.5 / 26 ms | 18 / 30 ms |
| 4,800 | 21 / 27 ms | 20.5 / 28 ms | 23 / 30 ms |
| 20,000 | 29.5 / 36 ms | 23.5 / 37 ms | 30 / 34 ms |

Firefox 161 measured 42 fresh navigations per arm at each scale across two runs. Paging the 4,800- and 20,000-row tables was 19–20 ms at p95
across all arms. The 20,000-row Wasm decoder used about 31 times less CPU time than JSON for the measured operation, but the browser did not
show a consistent first-paint or paging gain. The JavaScript binary arm captured most of the decode savings. Keep the Wasm viewer opt-in and
compare [live local Git delivery](GIT_SOURCE.md), larger scopes and actual HTTP compression before changing the default.

## Use and verification

In process, use **writeNativeBlockTable** for an owned frame or **readNativeBlockTable** for an allocation-free validated view. Keep the input buffer alive and unchanged while using the view or any of its strings. Each indexed lookup copies a fixed record and borrows the strings. Parsing checks the complete frame, record counts, flags, references and coordinates.

The experimental **sub0canvas history --blocks-native** writes one frame to stdout. The test-only **native_block_reader** reads it from stdin. The Git test pins one commit of Sub0Canvas, checks parity with the portable reader and the shared fields in JSON, and verifies repeated calls produce identical bytes.

Sub0Perf measures encoding, validated opening, and complete traversal at one and 4,800 rows. The portable traversal control reads the same input and visits the same fields. The deterministic gate pins bytes and row counts and requires zero allocations for opening and traversal. Local timing comparisons need a host baseline. Revisit extraction to Sub0Protocol once a second consumer exercises the generic target.

### Local measurements

Five interleaved Sub0Perf rounds on Linux x86-64 with GCC 15.2 Release, 2026-11-28. The fixtures exclude Git and block discovery.

| Rows | Native / portable bytes | Native encode | Native validated open | Native / portable full traversal |
|---:|---:|---:|---:|---:|
| 1 | 183 / 131 | 58.1 ns | 18.6 ns | 23.3 / 23.4 ns |
| 4,800 | 559,593 / 482,757 | 98.7 µs | 9.64 µs | 28.4 / 25.2 µs |

Each time is the median of five rounds. The large full-traversal samples ranged from 28.42 to 28.53 µs for native and 25.21 to 26.36 µs for portable. The native view opens without allocating and can then access a selected row directly. At 4,800 rows, its frame is about 16% larger and full traversal takes about 13% longer on this host. The CLI option remains experimental.
