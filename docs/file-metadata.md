# Read ZIP and .NET assembly metadata

Use `read_metadata` with an absolute `path` and an explicit `format`. The C11 reader examines bytes on Windows and Linux without loading a module, launching an interpreter or extracting files. It accepts a regular file with a single hard link and rejects final symbolic links and Windows reparse points. The binary input limit is **64 MiB**. The text document limit remains 8 MiB.

The optional `timeout_ms` is 1–60000 ms and defaults to 10000. Cancellation and the deadline are checked before and after the file read and throughout parsing. A synchronous file read can exceed that deadline. An interrupted parse returns `cancelled` or `timed_out` without a partial result.

## Inspect a package

Use `zip` for the directory of a ZIP, NuGet package or XLSX workbook.

```json
{
  "path": "D:\\work\\sample.nupkg",
  "format": "zip",
  "limit": 25,
  "offset": 0
}
```

On success, `status` is `ok`. The result includes `total`, `returned`, `entries` and `next_offset`. For each entry, `name` preserves the member name, `compressed_size` and `size` are the declared compressed and uncompressed byte counts, `crc32` is an unsigned decimal number, and `method` and `flags` are the numeric ZIP fields.

Use the returned `next_offset` on the same unchanged archive. A null value means the last page. The entry array can stop early to stay within a 32 KiB page budget. Each request reads the file again and validates the complete directory. Keep a caller-side page limit and deadline. Compare `hash_file` results before and after paging if the input may change.

| ZIP option | Range | Default |
| --- | --- | --- |
| `offset` | 0 through 65534 and at most the entry count | 0 |
| `limit` | 1 through 100 | 50 |

The reader supports single-disk ZIP32 with at most 65534 entries. Names are limited to 4096 bytes and must be ASCII or explicitly flagged UTF-8. ZIP64, split archives and legacy non-ASCII encodings are unsupported. The reader checks directory and local header bounds, names, compression methods and stored data ranges. It reports declared CRCs without decompressing or verifying member contents. Treat member names as untrusted data. Listing a workbook does not inspect worksheet cells or filters.

## Identify an assembly

Use `assembly` on a managed PE32 or PE32+ file. Omit the ZIP paging fields.

```json
{
  "path": "D:\\work\\Widget.dll",
  "format": "assembly"
}
```

A successful response can look like this.

```json
{
  "status": "ok",
  "format": "assembly",
  "name": "Widget",
  "version": "1.2.3.4",
  "culture": "en-US",
  "file_version": "5.3.0",
  "product_version": "5.3.0+abc"
}
```

The CLI Assembly table supplies the manifest name, four-part version and culture. Neutral culture is an empty string. The parser reads the `#~` or `#-` tables stream and the `#Strings` heap. It requires file-backed metadata in a single mapped section, up to 96 PE sections and 32 metadata streams. Name and culture are limited to 4096 UTF-8 bytes each.

The first version resource and first language string table supply the optional `FileVersion` and `ProductVersion` text. When text is unavailable, the reader falls back to four-part `VS_FIXEDFILEINFO` numbers. Missing or unreadable version resources produce null fields. The metadata does not establish code authenticity, signature validity, package origin or runtime compatibility.

## Interpret failures

| Status | Meaning |
| --- | --- |
| `validation_error` | Check the path, format, fields and paging range. |
| `not_found`, `permission_denied`, `io_error` | Check the input and filesystem access. |
| `too_large`, `encoding_error` | An input or name exceeds a bound, or its encoding is unsupported. |
| `not_supported` | Unsupported ZIP variant. |
| `invalid_zip`, `invalid_pe`, `invalid_metadata` | The requested structure is missing, inconsistent, truncated or outside the supported layout. |
| `not_managed` | The PE has no CLI directory. |
| `not_assembly` | The CLI metadata has no Assembly row, as with a module. |
