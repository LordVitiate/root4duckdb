#!/usr/bin/env python3
import hashlib
from pathlib import Path
import sys

if sys.argv[1] == "--hash":
    print(hashlib.sha256(Path(__file__).read_bytes()).hexdigest())
    raise SystemExit(0)

path = Path(sys.argv[1]) / "src/iceberg/parquet/parquet_reader.cc"
text = path.read_text()
old = """    if (context_ != nullptr) {
      ICEBERG_ARROW_RETURN_NOT_OK(context_->record_batch_reader_->Close());
      context_.reset();
    }"""
new = """    if (context_ != nullptr) {
      if (context_->record_batch_reader_ != nullptr) {
        ICEBERG_ARROW_RETURN_NOT_OK(context_->record_batch_reader_->Close());
      }
      context_.reset();
    }"""
if old in text:
    text = text.replace(old, new, 1)
elif new not in text:
    raise SystemExit("Unexpected Iceberg ParquetReader::Close implementation")

start = text.index("  Status InitReadContext() {")
end = text.index("\n private:", start)
body = text[start:end]
if "context_ = std::make_unique<ReadContext>();" in body:
    if body.count("context_->") != 3 or body.count("    return {};") != 1:
        raise SystemExit("Unexpected Iceberg ParquetReader::InitReadContext implementation")
    body = body.replace("context_ = std::make_unique<ReadContext>();", "auto context = std::make_unique<ReadContext>();")
    body = body.replace("context_->", "context->")
    body = body.replace("    return {};", "    context_ = std::move(context);\n    return {};", 1)
    text = text[:start] + body + text[end:]
elif "context_ = std::move(context);" not in body:
    raise SystemExit("Unexpected Iceberg ParquetReader::InitReadContext implementation")
if text != path.read_text():
    path.write_text(text)

path = Path(sys.argv[1]) / "cmake_modules/IcebergThirdpartyToolchain.cmake"
text = path.read_text()
start = text.index("function(resolve_arrow_dependency)")
end = text.index("\nendfunction()", start)
body = text[start:end]
old = "  set(ARROW_WITH_ZLIB ON)"
new = old + "\n  set(ARROW_WITH_ZSTD ON)"
if new not in body:
    if body.count(old) != 1:
        raise SystemExit("Unexpected Iceberg Arrow codec configuration")
    body = body.replace(old, new, 1)
old = """                       cpp
                       FIND_PACKAGE_ARGS
                       NAMES
                       Arrow
                       CONFIG)"""
new = "                       cpp)"
if old in body:
    body = body.replace(old, new, 1)
elif new not in body:
    raise SystemExit("Unexpected Iceberg Arrow dependency configuration")
old = "  fetchcontent_declare(VendoredArrow"
new = "  set(FETCHCONTENT_TRY_FIND_PACKAGE_MODE NEVER)\n\n" + old
if new not in body:
    if body.count(old) != 1:
        raise SystemExit("Unexpected Iceberg Arrow FetchContent declaration")
    body = body.replace(old, new, 1)
updated = text[:start] + body + text[end:]
if updated != text:
    path.write_text(updated)
