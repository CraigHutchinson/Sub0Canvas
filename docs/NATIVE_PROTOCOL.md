# Native block-table protocol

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
The reflection assertions still need a run on a capable toolchain. [GCC C++ standards support](https://gcc.gnu.org/projects/cxx-status.html)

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

### Results on Linux x86-64

The Wasm binary is 8,539 bytes and its JavaScript loader is 7,301 bytes. The Wasm heap stayed at a 16 MiB linear-memory capacity on both timed
fixtures. That capacity is separate from browser process memory. With Node 26, the 4,800-row frame took a median 11 µs to validate in Wasm
after a 9 µs copy, and 20 µs to validate in JavaScript. Loading and decoding a 128-row window together took about 69 µs in either path.
The Node report includes copy, validation, window, compile and module loading times.

On headless Firefox 161, the 4,800-row outline's median first paint was 18 ms on JavaScript and 28 ms on Wasm over five recorded navigations
per decoder. Page switches were 19 ms at p50 and 20 ms at p95 for both over 20 samples per decoder. The experiment remains opt-in. Native
interop is proved and there was no visible paging gain on this host.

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
