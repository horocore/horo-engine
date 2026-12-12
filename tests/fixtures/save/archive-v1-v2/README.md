# Archive compatibility corpus

These are synthetic unsigned archive fixtures for #1417 (SAV-002.14). Each file
contains lowercase hexadecimal pairs. The digest covers the complete decoded
archive, including the preamble and integrity trailer.

| File | Format | Optional record | Bytes | SHA-256 |
| --- | --- | --- | ---: | --- |
| v1.hex | 1 | Raw, 3 decoded bytes | 1907 | 37ac271f085739647eea48437dc4b48a0567532cc2b479d4e9788e5e541a2f5b |
| v2.hex | 2 | Deflate, 1024 decoded bytes | 1928 | c317e71f0769250f965acf9ac68948e604989140f9d69f955dba0d1996a0b343 |

## Provenance

The reference builder is `MakeArchiveWithUnknown` in
`tests/unit/runtime/save/SaveArchiveReaderTestHelpers.h` at commit
`87fb957d978eba157c069a0567cbf4d56898fae5`. The initial capture compiled that
revision's helper and `SaveTestUtils.h` against the Linux Release save libraries
used for this qualification. The arguments were `false`, `std::byte{0xa5}`,
`"1.2.3-preview.4"` and the compression flag (false for v1, true for v2).
The pair shares save schema 1 and a four-byte known record. Its optional
participant is `project.future.dlc.v1` at schema 9. These archives exercise the
wire format and detached migration contract. They do not represent customer
data or an application-specific gameplay schema.

## Format review

Keep existing vectors immutable when adding a writer version. Add another
fixture and record its generating revision, field or codec differences, byte
count and whole-file SHA-256. Include compatibility policy, migration route
and sequential versus checkpoint results in the review. The test pins the
digests independently and never regenerates files. If a fixture itself is
incorrect, include the old and new hashes, the reason and the affected
reader/writer versions in the format review before replacing it.
